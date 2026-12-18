using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace AIWorkspaceFlasher;

internal sealed record DiscoveredDevice(string ComPort, string Serial, string DeviceId)
{
    public string DisplayName => $"{ComPort}  ·  设备 {Serial}";
}

internal static class UsbDiscovery
{
    private const uint PresentDevices = 0x100;
    private const string RuntimePrefix = @"USB\VID_303A&PID_4001\";
    private const string PortsClassGuid = "{4d36e978-e325-11ce-bfc1-08002be10318}";

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_Device_ID_List_SizeW(out uint length, string? filter, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_Device_ID_ListW(string? filter, [Out] char[] buffer, uint length, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Locate_DevNodeW(out uint node, string id, uint flags);
    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Child(out uint child, uint node, uint flags);
    [DllImport("cfgmgr32.dll", ExactSpelling = true)]
    private static extern uint CM_Get_Sibling(out uint sibling, uint node, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint CM_Get_Device_IDW(uint node, StringBuilder id, uint length, uint flags);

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

    public static List<DiscoveredDevice> ListDevices()
    {
        var results = new List<DiscoveredDevice>();
        var livePorts = ActiveSerialPorts();
        for (int tries = 0; tries < 3; ++tries)
        {
            if (CM_Get_Device_ID_List_SizeW(out uint length, null, PresentDevices) != 0 ||
                length == 0 || length > 1048576) break;
            char[] data = new char[length];
            if (CM_Get_Device_ID_ListW(null, data, length, PresentDevices) != 0) continue;

            foreach (string id in new string(data).Split('\0', StringSplitOptions.RemoveEmptyEntries))
            {
                if (!id.StartsWith(RuntimePrefix, StringComparison.OrdinalIgnoreCase)) continue;
                string serial = id[RuntimePrefix.Length..];
                if (serial.Contains('\\') || string.IsNullOrWhiteSpace(serial)) continue;
                string? port = FindRuntimeComPort(id, livePorts);
                if (port is not null)
                    results.Add(new DiscoveredDevice(port, serial.ToUpperInvariant(), id));
            }
            results.Sort((a, b) => string.Compare(a.ComPort, b.ComPort, StringComparison.OrdinalIgnoreCase));
            return results;
        }
        return results;
    }

    private static string? FindRuntimeComPort(string runtimeDeviceId, HashSet<string> livePorts)
    {
        if (CM_Locate_DevNodeW(out uint root, runtimeDeviceId, 0) != 0 ||
            CM_Get_Child(out uint child, root, 0) != 0) return null;
        string? port = null;
        do
        {
            var id = new StringBuilder(256);
            if (CM_Get_Device_IDW(child, id, 256, 0) != 0 ||
                !id.ToString().StartsWith(@"USB\VID_303A&PID_4001&MI_", StringComparison.OrdinalIgnoreCase)) continue;
            string subPath = @"SYSTEM\CurrentControlSet\Enum\" + id;
            using var devKey = Registry.LocalMachine.OpenSubKey(subPath);
            // Switching between CoverDesk (CDC on MI_03) and AI Workspace (HID on MI_03, CDC on MI_04)
            // leaves a stale PortName under MI_03\Device Parameters even though MI_03 is now HIDClass.
            // Note: Windows 11 usbser.inf writes ClassGUID + Service=usbser without populating "Class".
            string? classGuid = devKey?.GetValue("ClassGUID") as string;
            string? service = devKey?.GetValue("Service") as string;
            string? devClass = devKey?.GetValue("Class") as string;
            bool isSerialPort =
                string.Equals(classGuid, PortsClassGuid, StringComparison.OrdinalIgnoreCase) ||
                string.Equals(service, "usbser", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(devClass, "Ports", StringComparison.OrdinalIgnoreCase);
            if (!isSerialPort) continue;
            using var paramKey = devKey?.OpenSubKey("Device Parameters");
            if (paramKey?.GetValue("PortName") is string name &&
                Regex.IsMatch(name, @"\ACOM[0-9]+\z") &&
                (livePorts.Count == 0 || livePorts.Contains(name)))
            {
                if (port is not null) return null;
                port = name;
            }
        } while (CM_Get_Sibling(out child, child, 0) == 0);
        return port;
    }
}
