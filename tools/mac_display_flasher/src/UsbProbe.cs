using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace MacDisplayFlasher;

internal sealed record UsbNode(string Id, string Parent, string[] Locations)
{
    public string Serial => Id[(Id.LastIndexOf('\\') + 1)..];
}

internal static class UsbProbe
{
    public const string BridgePrefix = @"USB\VID_1A86&PID_FE07\";
    public const string BootPrefix = @"USB\VID_4C4A&PID_2942\";
    public const string MacDisplayPrefix = @"USB\VID_3654&PID_4D44\";
    public const string CoverDeskPrefix = @"USB\VID_303A&PID_4001\";
    public const string BoardHubPrefix = @"USB\VID_1A86&PID_8091\";
    public const string BridgeHubPort = "#USB(1)";
    public const string TargetHubPort = "#USB(2)";

    private const uint PresentDevices = 0x100;
    private const string PortsClassGuid = "{4d36e978-e325-11ce-bfc1-08002be10318}";

    private static readonly DevPropKey LocationPaths = new()
    {
        Format = new Guid("A45C254E-DF1C-4EFD-8020-67D146A850E0"),
        Property = 37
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
    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Child(out uint child, uint node, uint flags);
    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Sibling(out uint sibling, uint node, uint flags);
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
                if (!id.StartsWith(BridgePrefix, StringComparison.OrdinalIgnoreCase) &&
                    !id.StartsWith(BootPrefix, StringComparison.OrdinalIgnoreCase) &&
                    !id.StartsWith(MacDisplayPrefix, StringComparison.OrdinalIgnoreCase) &&
                    !id.StartsWith(CoverDeskPrefix, StringComparison.OrdinalIgnoreCase))
                    continue;
                if (CM_Locate_DevNodeW(out uint node, id, 0) != 0 ||
                    CM_Get_Parent(out uint parent, node, 0) != 0) continue;
                var parentId = new StringBuilder(256);
                if (CM_Get_Device_IDW(parent, parentId, 256, 0) != 0) continue;
                nodes.Add(new UsbNode(id, parentId.ToString(), ReadLocations(node)));
            }
            return nodes.ToArray();
        }
        throw new IOException("无法读取 Windows USB 设备树，请重新接入设备。");
    }

    private static HashSet<string> ActiveSerialPorts()
    {
        var live = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        using var key = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DEVICEMAP\SERIALCOMM");
        if (key is null) return live;
        foreach (string valName in key.GetValueNames())
        {
            if (key.GetValue(valName) is string port && Regex.IsMatch(port, @"\ACOM[0-9]+\z"))
                live.Add(port);
        }
        return live;
    }

    public static string? FindComPortForUsbDevice(string usbDeviceId)
    {
        if (CM_Locate_DevNodeW(out uint root, usbDeviceId, 0) != 0) return null;
        var livePorts = ActiveSerialPorts();

        // Check root directly (single-interface CDC) or enumerate composite MI_xx children.
        string? direct = TryReadPortName(usbDeviceId, livePorts);
        if (direct is not null) return direct;

        if (CM_Get_Child(out uint child, root, 0) != 0) return null;
        string? port = null;
        do
        {
            var id = new StringBuilder(256);
            if (CM_Get_Device_IDW(child, id, 256, 0) != 0) continue;
            string? candidate = TryReadPortName(id.ToString(), livePorts);
            if (candidate is not null)
            {
                if (port is not null && !string.Equals(port, candidate, StringComparison.OrdinalIgnoreCase))
                    return null;
                port = candidate;
            }
        } while (CM_Get_Sibling(out child, child, 0) == 0);
        return port;
    }

    private static string? TryReadPortName(string pnpId, HashSet<string> livePorts)
    {
        using var devKey = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\" + pnpId);
        if (devKey is null) return null;
        // Windows 11 usbser.inf writes ClassGUID + Service=usbser without populating "Class".
        string? classGuid = devKey.GetValue("ClassGUID") as string;
        string? service = devKey.GetValue("Service") as string;
        string? devClass = devKey.GetValue("Class") as string;
        bool isSerialPort =
            string.Equals(classGuid, PortsClassGuid, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(service, "usbser", StringComparison.OrdinalIgnoreCase) ||
            string.Equals(devClass, "Ports", StringComparison.OrdinalIgnoreCase);
        if (!isSerialPort) return null;

        using var paramKey = devKey.OpenSubKey("Device Parameters");
        if (paramKey?.GetValue("PortName") is string name &&
            Regex.IsMatch(name, @"\ACOM[0-9]+\z") &&
            (livePorts.Count == 0 || livePorts.Contains(name)))
            return name;
        return null;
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
