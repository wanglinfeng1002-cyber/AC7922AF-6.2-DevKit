using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;

namespace AngryCatFlasher;

internal sealed record UsbNode(string Id, string Parent, string[] Locations)
{
    public string Serial => Id[(Id.LastIndexOf('\\') + 1)..];
}


internal static class UsbProbe
{
    private const uint PresentDevices = 0x100;
    private const string Runtime = @"USB\VID_303A&PID_4001\";
    private const string Bridge = @"USB\VID_1A86&PID_FE07\";
    private const string Boot = @"USB\VID_4C4A&PID_2942\";
    private const string Disc = @"USBSTOR\CDROM&VEN_FRENIX&PROD_COVER_DESK_CDROM&";
    private const string PortsClassGuid = "{4d36e978-e325-11ce-bfc1-08002be10318}";
    // Read the unfiltered hub tree. Unknown firmware or an unrecognised USB device
    // is not evidence that the target is absent.
    internal static bool BridgeAlone(UsbNode bridge)
    {
        const uint NoSuchDevnode = 0x0d;
        return CM_Locate_DevNodeW(out uint hub, bridge.Parent, 0) == 0 &&
               CM_Locate_DevNodeW(out uint device, bridge.Id, 0) == 0 &&
               CM_Get_Child(out uint first, hub, 0) == 0 && first == device &&
               CM_Get_Sibling(out _, device, 0) == NoSuchDevnode;
    }

    private static readonly DevPropKey LocationPaths = new()
    {
        Format = new Guid("A45C254E-DF1C-4EFD-8020-67D146A850E0"), Property = 37
    };

    [StructLayout(LayoutKind.Sequential)]
    private struct DevPropKey { public Guid Format; public uint Property; }

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_Device_ID_List_SizeW(out uint length, string? filter, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_Device_ID_ListW(string? filter, [Out] char[] buffer, uint length, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Locate_DevNodeW(out uint node, string id, uint flags);
    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Parent(out uint parent, uint node, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_Device_IDW(uint node, StringBuilder id, uint length, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_DevNode_PropertyW(uint node, in DevPropKey key, out uint type,
        [Out] byte[] buffer, ref uint length, uint flags);

    public static UsbNode[] Read()
    {
        for (int tries = 0; tries < 3; ++tries)
        {
            if (CM_Get_Device_ID_List_SizeW(out uint length, null, PresentDevices) != 0 ||
                length == 0 || length > 1048576) break;
            char[] data = new char[length];
            if (CM_Get_Device_ID_ListW(null, data, length, PresentDevices) != 0) continue;
            var nodes = new List<UsbNode>();
            foreach (string id in new string(data).Split('\0', StringSplitOptions.RemoveEmptyEntries))
            {
                bool disc = id.StartsWith(Disc, StringComparison.OrdinalIgnoreCase);
                if (!disc && !id.StartsWith(Runtime, StringComparison.OrdinalIgnoreCase) &&
                    !id.StartsWith(Bridge, StringComparison.OrdinalIgnoreCase) &&
                    !id.StartsWith(Boot, StringComparison.OrdinalIgnoreCase)) continue;
                if (CM_Locate_DevNodeW(out uint node, id, 0) != 0 ||
                    CM_Get_Parent(out uint parent, node, 0) != 0) continue;
                if (disc && CM_Get_Parent(out parent, parent, 0) != 0) continue;
                var parentId = new StringBuilder(256);
                if (CM_Get_Device_IDW(parent, parentId, 256, 0) != 0) continue;
                string[] locations = disc ? [] : ReadLocations(node);
                nodes.Add(new UsbNode(id, parentId.ToString(), locations));
            }
            return nodes.ToArray();
        }
        throw new IOException("无法读取 Windows USB 设备树。请重新接入设备。");
    }

    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Child(out uint child, uint node, uint flags);
    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Sibling(out uint sibling, uint node, uint flags);

    private static HashSet<string> ActiveSerialPorts()
    {
        var live = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        using var key = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DEVICEMAP\SERIALCOMM");
        if (key is null) return live;
        foreach (string valName in key.GetValueNames())
        {
            if (key.GetValue(valName) is string port &&
                System.Text.RegularExpressions.Regex.IsMatch(port, @"\ACOM[0-9]+\z"))
                live.Add(port);
        }
        return live;
    }

    private static string? TryReadSerialPort(string deviceId, HashSet<string> livePorts)
    {
        // Windows 11 usbser.inf populates ClassGUID + Service=usbser (without Class="Ports"),
        // while switching firmware modes can leave a stale PortName on a non-Ports interface.
        using var devKey = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\" + deviceId);
        string? classGuid = devKey?.GetValue("ClassGUID") as string;
        string? service = devKey?.GetValue("Service") as string;
        string? devClass = devKey?.GetValue("Class") as string;
        bool isSerialPort =
            string.Equals(classGuid, PortsClassGuid, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(service, "usbser", StringComparison.OrdinalIgnoreCase) ||
            string.Equals(devClass, "Ports", StringComparison.OrdinalIgnoreCase);
        if (!isSerialPort) return null;
        using var key = devKey?.OpenSubKey("Device Parameters");
        if (key?.GetValue("PortName") is string name &&
            System.Text.RegularExpressions.Regex.IsMatch(name, @"\ACOM[0-9]+\z") &&
            (livePorts.Count == 0 || livePorts.Contains(name)))
        {
            return name;
        }
        return null;
    }

    public static string? FindRuntimeComPort(string runtimeDeviceId)
    {
        if (!runtimeDeviceId.StartsWith(Runtime, StringComparison.OrdinalIgnoreCase) ||
            CM_Locate_DevNodeW(out uint root, runtimeDeviceId, 0) != 0) return null;
        var livePorts = ActiveSerialPorts();
        if (TryReadSerialPort(runtimeDeviceId, livePorts) is { } directPort)
            return directPort;
        if (CM_Get_Child(out uint child, root, 0) != 0) return null;
        string? port = null;
        do
        {
            var id = new StringBuilder(256);
            if (CM_Get_Device_IDW(child, id, 256, 0) != 0 ||
                !id.ToString().StartsWith(@"USB\VID_303A&PID_4001&MI_", StringComparison.OrdinalIgnoreCase)) continue;
            if (TryReadSerialPort(id.ToString(), livePorts) is { } name)
            {
                if (port is not null) return null;
                port = name;
            }
        } while (CM_Get_Sibling(out child, child, 0) == 0);
        return port;
    }

    private static string[] ReadLocations(uint node)
    {
        var data = new byte[4096];
        uint length = (uint)data.Length;
        return CM_Get_DevNode_PropertyW(node, in LocationPaths, out _, data, ref length, 0) == 0
            ? Encoding.Unicode.GetString(data, 0, (int)length).Split('\0', StringSplitOptions.RemoveEmptyEntries)
            : [];
    }

}
