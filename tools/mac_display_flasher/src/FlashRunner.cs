using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Microsoft.Win32.SafeHandles;

namespace MacDisplayFlasher;

internal enum DetectedMode
{
    None,
    DownloadReady,
    MacDisplayRuntime,
    AutoFlashBridge,
}

internal sealed record DetectedTarget(
    DetectedMode Mode,
    UsbNode? Bridge,
    UsbNode? BootNode,
    UsbNode? RuntimeNode,
    string? RuntimeComPort,
    string Summary);

internal sealed record FlashProgress(string Stage, string Detail, double Percent);

internal sealed class FlashRunner : IDisposable
{
    private static readonly StringComparer IdComparer = StringComparer.OrdinalIgnoreCase;
    private static readonly Regex BridgeSerial = new(@"\AAF-[A-Fa-f0-9]{24}\z");

    private readonly OfflinePackage _pkg;
    private readonly string _sessionDir;
    private readonly string? _autoFlashCliPath;

    public string BackupDirectory { get; }
    public string LogDirectory { get; }

    public FlashRunner(OfflinePackage pkg)
    {
        _pkg = pkg;
        string root = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "MacDisplayFlasher");
        BackupDirectory = Directory.CreateDirectory(Path.Combine(root, "backups")).FullName;
        LogDirectory = Directory.CreateDirectory(Path.Combine(root, "logs")).FullName;
        string sessionsRoot = Directory.CreateDirectory(Path.Combine(root, "session")).FullName;
        _sessionDir = Directory.CreateDirectory(Path.Combine(sessionsRoot, Guid.NewGuid().ToString("N"))).FullName;

        byte[]? afBytes = _pkg.ReadVerifiedAutoFlashCli();
        if (afBytes is not null)
        {
            _autoFlashCliPath = Path.Combine(_sessionDir, "autoflash_cli.exe");
            File.WriteAllBytes(_autoFlashCliPath, afBytes);
        }
    }

    public void Dispose()
    {
        try
        {
            if (Directory.Exists(_sessionDir))
                Directory.Delete(_sessionDir, recursive: true);
        }
        catch { }
    }

    public void AppendFileLog(string line)
    {
        try
        {
            string logPath = Path.Combine(LogDirectory, "flash-" + DateTime.Now.ToString("yyyyMMdd") + ".log");
            File.AppendAllText(logPath, $"{DateTime.Now:HH:mm:ss.fff} {line}{Environment.NewLine}", Encoding.UTF8);
        }
        catch { }
    }

    private static bool Is(UsbNode node, string prefix) =>
        node.Id.StartsWith(prefix, StringComparison.OrdinalIgnoreCase);

    private static bool IsBoardBridge(UsbNode bridge) =>
        bridge.Parent.StartsWith(UsbProbe.BoardHubPrefix, StringComparison.OrdinalIgnoreCase) &&
        bridge.Locations.Any(p => p.EndsWith(UsbProbe.BridgeHubPort, StringComparison.OrdinalIgnoreCase));

    private static bool IsBoardTargetPort(UsbNode bridge, UsbNode device) =>
        IsBoardBridge(bridge) &&
        IdComparer.Equals(device.Parent, bridge.Parent) &&
        bridge.Locations.Any(p =>
            p.EndsWith(UsbProbe.BridgeHubPort, StringComparison.OrdinalIgnoreCase) &&
            device.Locations.Contains(p[..^UsbProbe.BridgeHubPort.Length] + UsbProbe.TargetHubPort, IdComparer));

    private static bool SamePort(UsbNode one, UsbNode two) =>
        IdComparer.Equals(one.Parent, two.Parent) &&
        one.Locations.Intersect(two.Locations, IdComparer).Any();

    public DetectedTarget Detect()
    {
        UsbNode[] nodes = UsbProbe.Read();
        var bridges = nodes.Where(n => Is(n, UsbProbe.BridgePrefix)).ToArray();
        var boots = nodes.Where(n => Is(n, UsbProbe.BootPrefix)).ToArray();
        var macDisplays = nodes.Where(n => Is(n, UsbProbe.MacDisplayPrefix)).ToArray();

        if (bridges.Length > 1 || boots.Length > 1 || macDisplays.Length > 1)
            throw new IOException("检测到多台 WL83 / AutoFlash 设备，请只连接要烧录的一台目标板。");

        UsbNode? bridge = bridges.SingleOrDefault();
        if (bridge is not null && !IsBoardBridge(bridge))
            throw new IOException("检测到的 CH32 AutoFlash 不在 6.2 寸板载 USB Hub #USB(1) 端口上，拒绝操作。");

        if (boots.Length == 1)
        {
            UsbNode boot = boots[0];
            if (bridge is not null && !IsBoardTargetPort(bridge, boot))
                throw new IOException("WL83 下载口与板载 AutoFlash 不在同一 USB Hub（#USB(1)/#USB(2)），拒绝跨板烧录。");
            string suffix = bridge is not null ? $" · 同板 AutoFlash {bridge.Serial}" : " · 直连下载模式";
            return new DetectedTarget(
                DetectedMode.DownloadReady,
                bridge,
                boot,
                null,
                null,
                $"已就绪：WL83UBOOT1.00 下载口{suffix}");
        }

        if (macDisplays.Length == 1)
        {
            UsbNode md = macDisplays[0];
            if (bridge is not null && !IsBoardTargetPort(bridge, md))
                throw new IOException("MacDisplay 设备与板载 AutoFlash 不在同一 USB Hub，请只连接一台设备。");
            string? com = UsbProbe.FindComPortForUsbDevice(md.Id);
            string portLabel = com is not null ? $"{com}（自动进 Boot）" : "未找到 CDC 串口";
            return new DetectedTarget(
                DetectedMode.MacDisplayRuntime,
                bridge,
                null,
                md,
                com,
                $"MacDisplay 运行中 · {portLabel}");
        }

        if (bridge is not null)
        {
            string hint = _autoFlashCliPath is not null
                ? $"板载 AutoFlash {bridge.Serial}（将自动切换下载模式）"
                : $"板载 AutoFlash {bridge.Serial}（未内嵌 autoflash_cli，请按住 BOOT 键上电进入下载模式）";
            return new DetectedTarget(DetectedMode.AutoFlashBridge, bridge, null, null, null, hint);
        }

        return new DetectedTarget(
            DetectedMode.None,
            null,
            null,
            null,
            null,
            "未检测到 6.2 寸设备（MacDisplay / CH32 AutoFlash / WL83UBOOT1.00）");
    }

    public string ExecuteFlash(Action<FlashProgress> report, Action<string> log)
    {
        void LogBoth(string msg)
        {
            AppendFileLog(msg);
            log(msg);
        }

        report(new FlashProgress("校验离线包", "正在核对内置固件与 wl83loader.bin SHA-256…", 2));
        byte[] loader = _pkg.ReadVerifiedLoader();
        byte[] image = _pkg.ReadVerifiedFirmware();
        LogBoth($"离线包校验通过：fw={image.Length}B ({_pkg.ShortFirmwareHash}), loader={loader.Length}B");

        DetectedTarget target = Detect();
        LogBoth("当前设备状态：" + target.Summary);
        if (target.Mode == DetectedMode.None)
            throw new IOException("未检测到目标设备，请使用 USB-C 数据线连接后点击「刷新设备」。");

        bool usedAutoFlash = false;
        UsbNode bootNode;

        if (target.Mode == DetectedMode.DownloadReady)
        {
            bootNode = target.BootNode!;
        }
        else if (target.Mode == DetectedMode.MacDisplayRuntime && !string.IsNullOrEmpty(target.RuntimeComPort))
        {
            report(new FlashProgress("进入下载模式", $"向 {target.RuntimeComPort} 发送 JL_AUTO_BOOT…", 6));
            LogBoth($"向 {target.RuntimeComPort} 发送 JL_AUTO_BOOT，等待 WL83UBOOT1.00 枚举…");
            SendJlAutoBoot(target.RuntimeComPort);
            bootNode = WaitForVerifiedBootNode(target.Bridge, target.RuntimeNode, TimeSpan.FromSeconds(12));
            LogBoth("已进入 WL83UBOOT1.00 下载模式：" + bootNode.Id);
        }
        else if (target.Bridge is not null && _autoFlashCliPath is not null)
        {
            report(new FlashProgress("进入下载模式", "正在通过板载 CH32 AutoFlash 切换 WL83 下载模式…", 6));
            LogBoth("调用内置 autoflash_cli.exe enter-boot…");
            string deviceId = QueryAutoFlashDeviceId(target.Bridge.Serial);
            RunAutoFlashJson("enter-boot", deviceId);
            usedAutoFlash = true;
            bootNode = WaitForVerifiedBootNode(target.Bridge, null, TimeSpan.FromSeconds(12));
            LogBoth("AutoFlash 已验证同板 WL83UBOOT1.00：" + bootNode.Id);
        }
        else
        {
            throw new IOException(
                "当前设备未处于 WL83UBOOT1.00 下载模式，且未检测到可用的 MacDisplay CDC 串口或内置 autoflash_cli.exe。\n" +
                "请按住开发板 BOOT 键重新上电进入 WL83UBOOT1.00 下载模式后重试。");
        }

        string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss");
        string backupFile = Path.Combine(BackupDirectory, $"wl83-16m-backup-{stamp}.bin");
        LogBoth("16 MiB 写前备份路径：" + backupFile);

        void ValidateBinding()
        {
            UsbNode[] live = UsbProbe.Read();
            var boots = live.Where(n => Is(n, UsbProbe.BootPrefix)).ToArray();
            if (boots.Length != 1 || !IdComparer.Equals(boots[0].Id, bootNode.Id) || !SamePort(bootNode, boots[0]))
                throw new IOException("唯一下载口已断开或发生变化，已中止操作。");
            if (target.Bridge is not null)
            {
                var bridges = live.Where(n => Is(n, UsbProbe.BridgePrefix)).ToArray();
                if (bridges.Length != 1 || !IdComparer.Equals(bridges[0].Id, target.Bridge.Id) ||
                    !IsBoardTargetPort(bridges[0], boots[0]))
                    throw new IOException("板载 AutoFlash 与 WL83 下载口拓扑核对失败，已中止操作。");
            }
        }

        string lastLoggedStage = "";
        int lastLoggedPct = -1;
        Wl83Flasher.Flash(
            bootNode.Id,
            loader,
            image,
            backupFile,
            ValidateBinding,
            (stage, pct) =>
            {
                double overall = MapOverallPercent(stage, pct);
                report(new FlashProgress(stage, $"{stage} ({pct}%)", overall));
                if (stage != lastLoggedStage || pct == 100 || pct >= lastLoggedPct + 20)
                {
                    lastLoggedStage = stage;
                    lastLoggedPct = pct;
                    LogBoth($"[{pct,3}%] {stage}");
                }
            },
            runAppAfterVerify: !usedAutoFlash);

        if (usedAutoFlash && target.Bridge is not null)
        {
            report(new FlashProgress("重启运行", "正在通过 AutoFlash 重启设备进入新固件…", 98));
            string deviceId = QueryAutoFlashDeviceId(target.Bridge.Serial);
            RunAutoFlashJson("restart", deviceId);
            LogBoth("已通过 AutoFlash 触发正常重启。");
        }
        else
        {
            report(new FlashProgress("重启运行", "已发送 0xFC0C 软重启指令，设备正在启动 Mac 副屏固件…", 98));
            LogBoth("已发送 0xFC0C 软重启指令。");
        }

        report(new FlashProgress("烧录完成", "FLASH_VERIFY_OK · 写前 16 MiB 备份已校验保存", 100));
        return backupFile;
    }

    private static double MapOverallPercent(string stage, int pct)
    {
        if (stage.Contains("写前备份")) return 10 + pct * 0.35;
        if (stage.Contains("写入差异")) return 45 + pct * 0.25;
        if (stage.Contains("回读镜像")) return 70 + pct * 0.26;
        if (stage == "FLASH_VERIFY_OK") return 97;
        return 8;
    }

    private static UsbNode WaitForVerifiedBootNode(UsbNode? bridge, UsbNode? previousRuntime, TimeSpan timeout)
    {
        var sw = Stopwatch.StartNew();
        while (sw.Elapsed < timeout)
        {
            UsbNode[] nodes = UsbProbe.Read();
            var boots = nodes.Where(n => Is(n, UsbProbe.BootPrefix)).ToArray();
            if (boots.Length == 1)
            {
                UsbNode boot = boots[0];
                bool ok = true;
                if (bridge is not null && !IsBoardTargetPort(bridge, boot)) ok = false;
                if (previousRuntime is not null && !SamePort(previousRuntime, boot)) ok = false;
                if (ok)
                {
                    Thread.Sleep(500); // Let Windows finish Disk interface enumeration.
                    return boot;
                }
            }
            Thread.Sleep(250);
        }
        throw new IOException("等待 WL83UBOOT1.00 下载口超时，请检查 USB 连接或手动按住 BOOT 键上电重试。");
    }

    private string QueryAutoFlashDeviceId(string expectedSerial)
    {
        if (!BridgeSerial.IsMatch(expectedSerial))
            throw new IOException("板载 AutoFlash 序列号格式无效：" + expectedSerial);
        var listed = RunAutoFlashJson("list");
        if (listed.GetProperty("count").GetInt32() != 1)
            throw new IOException("AutoFlash 枚举数量不为 1，请只连接一台设备。");
        var dev = listed.GetProperty("devices")[0];
        string serial = dev.GetProperty("serial_number").GetString() ?? "";
        string devId = dev.GetProperty("device_id").GetString() ?? "";
        if (!IdComparer.Equals(serial, expectedSerial))
            throw new IOException("AutoFlash 序列号与 USB 拓扑不一致。");
        return devId;
    }

    private JsonElement RunAutoFlashJson(string action, params string[] args)
    {
        if (_autoFlashCliPath is null)
            throw new InvalidOperationException("未内嵌 autoflash_cli.exe。");
        var psi = new ProcessStartInfo(_autoFlashCliPath)
        {
            WorkingDirectory = _sessionDir,
            CreateNoWindow = true,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
            StandardErrorEncoding = Encoding.UTF8,
        };
        psi.ArgumentList.Add(action);
        foreach (string a in args) psi.ArgumentList.Add(a);

        using var proc = Process.Start(psi) ?? throw new IOException("无法启动 autoflash_cli.exe。");
        var outTask = proc.StandardOutput.ReadToEndAsync();
        var errTask = proc.StandardError.ReadToEndAsync();
        if (!proc.WaitForExit(22000))
        {
            proc.Kill(entireProcessTree: true);
            proc.WaitForExit();
            throw new TimeoutException("autoflash_cli.exe 操作超时。");
        }
        string output = outTask.GetAwaiter().GetResult().TrimStart('\uFEFF').Trim();
        string err = errTask.GetAwaiter().GetResult().Trim();
        if (output.Length == 0)
            throw new IOException($"AutoFlash ({action}) 无输出：{err}");
        using var doc = JsonDocument.Parse(output);
        var root = doc.RootElement;
        if (proc.ExitCode != 0 || !root.TryGetProperty("ok", out var ok) || ok.ValueKind != JsonValueKind.True)
        {
            string reason = root.TryGetProperty("error", out var e) ? (e.GetString() ?? action) : action;
            throw new IOException($"AutoFlash ({action}) 失败：{reason}");
        }
        return root.Clone();
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Dcb
    {
        public uint Length, Baud, Flags;
        public ushort Reserved, XonLimit, XoffLimit;
        public byte ByteSize, Parity, StopBits, Xon, Xoff, Error, Eof, Evt;
        public ushort Reserved1;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct CommTimeouts { public uint Interval, ReadMul, ReadConst, WriteMul, WriteConst; }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
    private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr attrs, uint disp, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetCommState(SafeFileHandle f, ref Dcb dcb);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetCommState(SafeFileHandle f, ref Dcb dcb);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetCommTimeouts(SafeFileHandle f, ref CommTimeouts t);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool EscapeCommFunction(SafeFileHandle f, uint fn);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool WriteFile(SafeFileHandle f, byte[] b, int len, out int written, IntPtr ov);

    private static void SendJlAutoBoot(string comName)
    {
        if (!Regex.IsMatch(comName, @"\ACOM[0-9]+\z"))
            throw new IOException("无效串口名：" + comName);

        using var handle = CreateFileW(@"\\.\" + comName, 0xC0000000, 0, IntPtr.Zero, 3, 0, IntPtr.Zero);
        if (handle.IsInvalid)
            throw new Win32Exception(Marshal.GetLastWin32Error(), $"无法打开串口 {comName}，请关闭占用该串口的程序后重试。");

        var dcb = new Dcb { Length = (uint)Marshal.SizeOf<Dcb>() };
        if (GetCommState(handle, ref dcb))
        {
            dcb.Baud = 115200;
            dcb.ByteSize = 8;
            dcb.Parity = 0;
            dcb.StopBits = 0;
            dcb.Flags = 1u | (1u << 4) | (1u << 12);
            SetCommState(handle, ref dcb);
        }
        var timeouts = new CommTimeouts { WriteConst = 1500, ReadConst = 500 };
        SetCommTimeouts(handle, ref timeouts);
        EscapeCommFunction(handle, 5); // SETDTR
        EscapeCommFunction(handle, 3); // SETRTS
        Thread.Sleep(150);

        byte[] cmd = Encoding.ASCII.GetBytes("JL_AUTO_BOOT\r\n");
        WriteFile(handle, cmd, cmd.Length, out _, IntPtr.Zero);
    }
}
