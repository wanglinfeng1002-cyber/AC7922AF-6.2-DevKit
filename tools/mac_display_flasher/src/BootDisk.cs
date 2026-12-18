// Resolve only the unique disk interface descended from the verified WL83 USB node.
#nullable disable
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;

namespace MacDisplayFlasher;

internal static class BootDisk
{
    private static readonly StringComparer IgnoreCase = StringComparer.OrdinalIgnoreCase;

    internal static string Resolve(string id) =>
        UniquePath(Interfaces(DiskGuid), id) ?? throw new IOException("未找到已核对的 WL83 磁盘接口。");

    private static readonly Guid DiskGuid = new Guid("53f56307-b6bf-11d0-94f2-00a0c91efb8b");
    private static readonly Regex PhysicalUsb = new Regex(
        @"^USB\\VID_[0-9A-F]{4}&PID_[0-9A-F]{4}\\[^\\]+$",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

    private sealed class DeviceInterface
    {
        internal string Path, Owner;
    }

    private static string NodeId(uint node)
    {
        var text = new StringBuilder(256);
        if (CM_Get_Device_IDW(node, text, (uint)text.Capacity, 0) != 0)
            throw new IOException("PnP 实例 ID 暂不可用");
        return text.ToString();
    }

    private static string UniquePath(IEnumerable<DeviceInterface> interfaces, string owner)
    {
        var paths = interfaces.Where(x => IgnoreCase.Equals(x.Owner, owner))
            .Select(x => x.Path).Distinct(IgnoreCase).ToArray();
        if (paths.Length > 1)
            throw new IOException("目标设备具有多个同类 Windows 接口，拒绝选择");
        return paths.SingleOrDefault();
    }

    private static List<DeviceInterface> Interfaces(Guid guid)
    {
        var result = new List<DeviceInterface>();
        var list = SetupDiGetClassDevsW(ref guid, null, IntPtr.Zero, 0x12); // PRESENT | DEVICEINTERFACE
        if (list == new IntPtr(-1)) throw new Win32Exception(Marshal.GetLastWin32Error());
        try
        {
            for (uint i = 0; ; i++)
            {
                var entry = new InterfaceData { Size = Marshal.SizeOf(typeof(InterfaceData)) };
                if (!SetupDiEnumDeviceInterfaces(list, IntPtr.Zero, ref guid, i, ref entry))
                {
                    int error = Marshal.GetLastWin32Error();
                    if (error == 259) break;
                    throw new Win32Exception(error);
                }
                uint needed;
                SetupDiGetDeviceInterfaceDetailW(list, ref entry, IntPtr.Zero, 0, out needed, IntPtr.Zero);
                if (Marshal.GetLastWin32Error() != 122 || needed < 8 || needed > 65536) continue;
                var data = Marshal.AllocHGlobal((int)needed);
                try
                {
                    Marshal.WriteInt32(data, IntPtr.Size == 8 ? 8 : 6);
                    var info = new DeviceData { Size = Marshal.SizeOf(typeof(DeviceData)) };
                    if (!SetupDiGetDeviceInterfaceDetailW(list, ref entry, data, needed, out needed, ref info))
                        continue;
                    string path = Marshal.PtrToStringUni(IntPtr.Add(data, 4));
                    uint cursor = info.Node;
                    for (int depth = 0; depth < 32; depth++)
                    {
                        string id = NodeId(cursor);
                        if (PhysicalUsb.IsMatch(id))
                        {
                            result.Add(new DeviceInterface { Path = path, Owner = id });
                            break;
                        }
                        uint parent;
                        if (CM_Get_Parent(out parent, cursor, 0) != 0) break;
                        cursor = parent;
                    }
                }
                catch (IOException) { }
                catch (Win32Exception) { }
                finally { Marshal.FreeHGlobal(data); }
            }
        }
        finally { SetupDiDestroyDeviceInfoList(list); }
        return result;
    }

    [StructLayout(LayoutKind.Sequential)] private struct InterfaceData { internal int Size; internal Guid Class; internal uint Flags; internal IntPtr Reserved; }
    [StructLayout(LayoutKind.Sequential)] private struct DeviceData { internal int Size; internal Guid Class; internal uint Node; internal IntPtr Reserved; }
    [DllImport("cfgmgr32.dll")] private static extern uint CM_Get_Parent(out uint parent, uint node, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)] private static extern uint CM_Get_Device_IDW(uint node, StringBuilder id, uint size, uint flags);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)] private static extern IntPtr SetupDiGetClassDevsW(ref Guid guid, string enumerator, IntPtr parent, uint flags);
    [DllImport("setupapi.dll", SetLastError = true)] private static extern bool SetupDiEnumDeviceInterfaces(IntPtr set, IntPtr device, ref Guid guid, uint index, ref InterfaceData entry);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)] private static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr set, ref InterfaceData entry, IntPtr detail, uint size, out uint needed, IntPtr device);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)] private static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr set, ref InterfaceData entry, IntPtr detail, uint size, out uint needed, ref DeviceData device);
    [DllImport("setupapi.dll", SetLastError = true)] private static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
}
