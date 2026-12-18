using System.Runtime.InteropServices;
using System.Windows.Interop;

namespace AngryCatHost;

internal readonly record struct InputSignal(bool IsMouse, int Code, int State, int Kpm, int X=0, int Y=0);

// 不转换为文本。仅在用户打开同步且副屏握手成功时转发物理按键和光标位置。
internal sealed class GlobalInputHook : IDisposable
{
    private const int WmInput = 0x00FF;
    private const uint RidInput = 0x10000003;
    private const uint RidevInputSink = 0x00000100;
    private const uint RimTypeMouse = 0;
    private const uint RimTypeKeyboard = 1;
    private const ushort RiKeyBreak = 0x0001;
    [DllImport("user32.dll")]
    private static extern uint MapVirtualKeyW(uint code, uint mapType);

    private static int PhysicalKey(RawKeyboard kb)
    {
        if (kb.VKey is 0 or 255 || kb.MakeCode == 255) return 0;
        if (kb.VKey == 0x13) return 325;
        if (kb.VKey == 0x90) return 69;
        if (kb.VKey == 0x2c) return 311;
        // 部分远程或软件输入设备只提供虚拟键。优先保留真实键盘的 E0 和左右修饰键。
        uint code = kb.MakeCode != 0 ? kb.MakeCode : MapVirtualKeyW(kb.VKey, 4);
        if (code == 0) return 0;
        return (int)(code & 255) | ((kb.Flags & 2) != 0 || (code >> 8) == 0xe0 ? 256 : 0);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RawInputDevice
    {
        public ushort usUsagePage;
        public ushort usUsage;
        public uint dwFlags;
        public IntPtr hwndTarget;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RawInputHeader
    {
        public uint dwType;
        public uint dwSize;
        public IntPtr hDevice;
        public IntPtr wParam;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RawMouse
    {
        public ushort usFlags;
        public ushort usPadding;
        public ushort usButtonFlags;
        public ushort usButtonData;
        public uint ulRawButtons;
        public int lLastX;
        public int lLastY;
        public uint ulExtraInformation;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RawKeyboard
    {
        public ushort MakeCode;
        public ushort Flags;
        public ushort Reserved;
        public ushort VKey;
        public uint Message;
        public uint ExtraInformation;
    }

    [StructLayout(LayoutKind.Explicit)]
    private struct RawInputUnion
    {
        [FieldOffset(0)] public RawMouse mouse;
        [FieldOffset(0)] public RawKeyboard keyboard;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RawInput
    {
        public RawInputHeader header;
        public RawInputUnion data;
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool RegisterRawInputDevices(
        [MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] RawInputDevice[] pRawInputDevices,
        uint uiNumDevices, uint cbSize);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern uint GetRawInputData(
        IntPtr hRawInput, uint uiCommand, IntPtr pData, ref uint pcbSize, uint cbSizeHeader);

    private HwndSource? _source;
    private readonly HashSet<int> _heldKeys = new();
    private readonly Queue<long> _recentTicks = new();
    private int _buttons;
    private bool _pendingMove;
    private readonly System.Windows.Threading.DispatcherTimer _motion = new()
        { Interval = TimeSpan.FromMilliseconds(33) };
    public void Clear()
    {
        _heldKeys.Clear();
        _recentTicks.Clear();
        _buttons = 0;
        _pendingMove = false;
    }
    private void EmitMouse(int pressed)
    {
        _pendingMove = false;
        var pos = System.Windows.Forms.Cursor.Position;
        var area = System.Windows.Forms.SystemInformation.VirtualScreen;
        static int Scale(int offset, int size) => Math.Clamp(1000 * offset / Math.Max(1, size - 1), 0, 1000);
        SignalReceived?.Invoke(new InputSignal(true, pressed, _buttons, 0,
            Scale(pos.X-area.Left, area.Width), Scale(pos.Y-area.Top, area.Height)));
    }

    public bool Enabled { get; set; }
    public bool Registered { get; private set; }
    public event Action<InputSignal>? SignalReceived;

    public bool Attach(IntPtr hwnd)
    {
        _source = HwndSource.FromHwnd(hwnd);
        if (_source == null) return false;
        _source.AddHook(WndProc);

        var devices = new RawInputDevice[]
        {
            new() { usUsagePage = 0x01, usUsage = 0x06, dwFlags = RidevInputSink, hwndTarget = hwnd }, // Keyboard
            new() { usUsagePage = 0x01, usUsage = 0x02, dwFlags = RidevInputSink, hwndTarget = hwnd }, // Mouse
        };
        Registered = RegisterRawInputDevices(devices, (uint)devices.Length, (uint)Marshal.SizeOf<RawInputDevice>());
        _motion.Tick += (_,_) => { if (Enabled && _pendingMove) EmitMouse(0); };
        _motion.Start();
        return Registered;
    }

    public int CurrentKpm(bool add=false)
    {
        long now = Environment.TickCount64;
        if(add) _recentTicks.Enqueue(now);
        while (_recentTicks.Count > 0 && now - _recentTicks.Peek() > 10_000)
            _recentTicks.Dequeue();
        return Math.Min(999, _recentTicks.Count * 6);
    }

    private IntPtr WndProc(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (msg == WmInput && Enabled)
        {
            ProcessRawInput(lParam);
        }
        return IntPtr.Zero;
    }

    private void ProcessRawInput(IntPtr hRawInput)
    {
        uint size = 0;
        uint hdrSize = (uint)Marshal.SizeOf<RawInputHeader>();
        if (GetRawInputData(hRawInput, RidInput, IntPtr.Zero, ref size, hdrSize) != 0 || size == 0 || size > 4096)
            return;

        IntPtr buf = Marshal.AllocHGlobal((int)size);
        try
        {
            if (GetRawInputData(hRawInput, RidInput, buf, ref size, hdrSize) != size)
                return;

            var header = Marshal.PtrToStructure<RawInputHeader>(buf);
            IntPtr dataPtr = IntPtr.Add(buf, (int)hdrSize);

            if (header.dwType == RimTypeKeyboard)
            {
                var kb = Marshal.PtrToStructure<RawKeyboard>(dataPtr);
                int scan = PhysicalKey(kb);
                // 87 键忽略独立数字区，保留 E0 导航键和主键区数字。
                if (scan is 0 or 55 or 69 or 284 or 309 or (>=71 and <=83)) return;
                bool up = (kb.Flags & RiKeyBreak) != 0;
                if (up ? !_heldKeys.Remove(scan) : !_heldKeys.Add(scan)) return;
                SignalReceived?.Invoke(new(false, scan, up ? 0 : 1, up ? 0 : CurrentKpm(true)));
                if (scan == 325 && !up)
                {
                    _heldKeys.Remove(scan);
                    SignalReceived?.Invoke(new(false, scan, 0, 0));
                }
            }
            else if (header.dwType == RimTypeMouse)
            {
                var mouse = Marshal.PtrToStructure<RawMouse>(dataPtr);
                if (mouse.lLastX != 0 || mouse.lLastY != 0) _pendingMove = true;
                for (int i = 0; i < 3; ++i)
                {
                    int flag = 1 << (2*i), bit = 1 << i;
                    if ((mouse.usButtonFlags & flag) != 0) { _buttons |= bit; EmitMouse(bit); }
                    if ((mouse.usButtonFlags & (flag << 1)) != 0) { _buttons &= ~bit; EmitMouse(0); }
                }
            }
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public void Dispose()
    {
        _motion.Stop();
        if (_source != null)
        {
            _source.RemoveHook(WndProc);
            _source = null;
        }
    }
}
