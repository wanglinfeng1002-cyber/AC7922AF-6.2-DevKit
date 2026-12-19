using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

namespace AngryCatHost;

internal sealed class Win32Serial : IDisposable
{
    private const uint GenericRead = 0x80000000;
    private const uint GenericWrite = 0x40000000;
    private const uint OpenExisting = 3;
    private const uint PurgeRxAbort = 0x0002;
    private const uint PurgeRxClear = 0x0008;
    private const uint PurgeTxAbort = 0x0001;
    private const uint PurgeTxClear = 0x0004;
    private const uint SetDtr = 5;
    private const uint ClrRts = 4;

    [StructLayout(LayoutKind.Sequential)]
    private struct Dcb
    {
        public uint DCBlength;
        public uint BaudRate;
        public uint Flags;
        public ushort wReserved;
        public ushort XonLim;
        public ushort XoffLim;
        public byte ByteSize;
        public byte Parity;
        public byte StopBits;
        public sbyte XonChar;
        public sbyte XoffChar;
        public sbyte ErrorChar;
        public sbyte EofChar;
        public sbyte EvtChar;
        public ushort wReserved1;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct CommTimeouts
    {
        public uint ReadIntervalTimeout;
        public uint ReadTotalTimeoutMultiplier;
        public uint ReadTotalTimeoutConstant;
        public uint WriteTotalTimeoutMultiplier;
        public uint WriteTotalTimeoutConstant;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateFileW(
        string lpFileName, uint dwDesiredAccess, uint dwShareMode, IntPtr lpSecurityAttributes,
        uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetCommState(SafeFileHandle hFile, ref Dcb lpDCB);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetCommState(SafeFileHandle hFile, ref Dcb lpDCB);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetCommTimeouts(SafeFileHandle hFile, ref CommTimeouts lpCommTimeouts);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool EscapeCommFunction(SafeFileHandle hFile, uint dwFunc);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool PurgeComm(SafeFileHandle hFile, uint dwFlags);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool ReadFile(
        SafeFileHandle hFile, [Out] byte[] lpBuffer, uint nNumberOfBytesToRead,
        out uint lpNumberOfBytesRead, IntPtr lpOverlapped);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool WriteFile(
        SafeFileHandle hFile, byte[] lpBuffer, uint nNumberOfBytesToWrite,
        out uint lpNumberOfBytesWritten, IntPtr lpOverlapped);

    private readonly SafeFileHandle _handle;
    private readonly object _ioLock = new();
    private bool _disposed;

    public string PortName { get; }

    public Win32Serial(string portName, uint baudRate = 460800)
    {
        PortName = portName;
        _handle = CreateFileW($@"\\.\{portName}", GenericRead | GenericWrite, 0, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero);
        if (_handle.IsInvalid)
            throw new Win32Exception(Marshal.GetLastWin32Error(), $"无法打开串口 {portName}");

        try
        {
            var dcb = new Dcb { DCBlength = (uint)Marshal.SizeOf<Dcb>() };
            if (!GetCommState(_handle, ref dcb))
                throw new Win32Exception(Marshal.GetLastWin32Error(), "读取串口参数失败");

            dcb.BaudRate = baudRate;
            dcb.ByteSize = 8;
            dcb.Parity = 0;   // NOPARITY
            dcb.StopBits = 0; // ONESTOPBIT
            // fBinary=1, fDtrControl=ENABLE (1 << 4), fRtsControl=DISABLE (0)
            dcb.Flags = 0x0001u | (1u << 4);
            if (!SetCommState(_handle, ref dcb))
                throw new Win32Exception(Marshal.GetLastWin32Error(), "设置串口参数失败");

            var timeouts = new CommTimeouts
            {
                ReadIntervalTimeout = 15,
                ReadTotalTimeoutMultiplier = 0,
                ReadTotalTimeoutConstant = 40,
                WriteTotalTimeoutMultiplier = 0,
                WriteTotalTimeoutConstant = 250,
            };
            SetCommTimeouts(_handle, ref timeouts);
            EscapeCommFunction(_handle, ClrRts);
            EscapeCommFunction(_handle, SetDtr);
            PurgeComm(_handle, PurgeRxClear | PurgeTxClear);
            // WL83 cdc.c resets endpoints on SET_CONTROL_LINE_STATE; wait briefly before first command.
            Thread.Sleep(180);
            PurgeComm(_handle, PurgeRxClear | PurgeTxClear);
        }
        catch
        {
            _handle.Dispose();
            throw;
        }
    }

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    private static extern int CM_Locate_DevNodeW(out uint node, string instance, uint flags);
    [DllImport("cfgmgr32.dll")]
    private static extern int CM_Get_Child(out uint child, uint parent, uint flags);
    [DllImport("cfgmgr32.dll")]
    private static extern int CM_Get_Sibling(out uint sibling, uint node, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    private static extern int CM_Get_Device_IDW(uint node, StringBuilder id, int length, uint flags);

    private const string PortsClassGuid = "{4d36e978-e325-11ce-bfc1-08002be10318}";

    private static string? TryReadPort(string deviceId)
    {
        using var devKey = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\" + deviceId);
        string? classGuid = devKey?.GetValue("ClassGUID") as string;
        string? service = devKey?.GetValue("Service") as string;
        string? devClass = devKey?.GetValue("Class") as string;
        bool isSerialPort =
            string.Equals(classGuid, PortsClassGuid, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(service, "usbser", StringComparison.OrdinalIgnoreCase) ||
            string.Equals(devClass, "Ports", StringComparison.OrdinalIgnoreCase);
        if (!isSerialPort) return null;
        using var parms = devKey?.OpenSubKey("Device Parameters");
        if (parms?.GetValue("PortName") is string com && com.StartsWith("COM") &&
            int.TryParse(com.AsSpan(3), out int n) && n > 0) return com;
        return null;
    }

    // 只认当前枚举的串口及其真实设备节点（兼容单 CDC 及复合设备任意 MI_xx 接口），避免旧 COM 号串台。
    public static string? FindPort(string serial)
    {
        string rootId = @"USB\VID_303A&PID_4001\" + serial;
        if (CM_Locate_DevNodeW(out uint root, rootId, 0) != 0) return null;
        if (TryReadPort(rootId) is { } directCom) return directCom;
        if (CM_Get_Child(out uint child, root, 0) != 0) return null;
        do
        {
            var id = new StringBuilder(512);
            if (CM_Get_Device_IDW(child, id, id.Capacity, 0) != 0 ||
                !id.ToString().StartsWith(@"USB\VID_303A&PID_4001&MI_", StringComparison.OrdinalIgnoreCase)) continue;
            if (TryReadPort(id.ToString()) is { } com) return com;
        } while (CM_Get_Sibling(out child, child, 0) == 0);
        return null;
    }

    public void WriteLine(string line)
    {
        byte[] data = Encoding.ASCII.GetBytes(line + "\n");
        lock (_ioLock)
        {
            if (_disposed) throw new ObjectDisposedException(nameof(Win32Serial));
            if (!WriteFile(_handle, data, (uint)data.Length, out uint written, IntPtr.Zero) || written != data.Length)
                throw new IOException($"串口 {PortName} 写入失败");
        }
    }

    public string? Query(string command, string expectedPrefix, int timeoutMs = 600)
    {
        byte[] data = Encoding.ASCII.GetBytes(command + "\n");
        var sb = new StringBuilder();
        var buf = new byte[256];
        long deadline = Environment.TickCount64 + timeoutMs;

        lock (_ioLock)
        {
            if (_disposed) throw new ObjectDisposedException(nameof(Win32Serial));
            PurgeComm(_handle, PurgeRxClear);
            if (!WriteFile(_handle, data, (uint)data.Length, out uint written, IntPtr.Zero) || written != data.Length)
                throw new IOException($"串口 {PortName} 写入失败");

            while (Environment.TickCount64 < deadline)
            {
                if (!ReadFile(_handle, buf, (uint)buf.Length, out uint read, IntPtr.Zero))
                    throw new IOException($"串口 {PortName} 读取失败");
                if (read == 0) continue;

                for (int i = 0; i < read; ++i)
                {
                    char c = (char)buf[i];
                    if (c == '\n')
                    {
                        string line = sb.ToString().Trim();
                        sb.Clear();
                        if (line.StartsWith(expectedPrefix, StringComparison.Ordinal) ||
                            line.StartsWith("ERR ", StringComparison.Ordinal))
                            return line;
                    }
                    else if (c != '\r')
                    {
                        sb.Append(c);
                    }
                }
            }
        }
        return null;
    }

    public void Dispose()
    {
        lock (_ioLock)
        {
            if (_disposed) return;
            _disposed = true;
            PurgeComm(_handle, PurgeRxAbort | PurgeTxAbort);
            _handle.Dispose();
        }
    }
}
