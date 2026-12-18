using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AngryCatFlasher;

internal enum TargetMode { Runtime, AutoFlash, Download }

internal sealed record BoardTarget(
    string BridgeId,
    UsbNode Bridge,
    UsbNode? Device,
    TargetMode Mode,
    string? ComPort)
{
    public string ShortBridge => Bridge.Serial.Length >= 11 ? Bridge.Serial[..11] : Bridge.Serial;

    public string DisplayName => Mode switch
    {
        TargetMode.Runtime when Device is { } d && !string.IsNullOrEmpty(ComPort) =>
            $"{ComPort}  ·  设备 {d.Serial}  (AutoFlash {ShortBridge}…)",
        TargetMode.Runtime when Device is { } d =>
            $"设备 {d.Serial}  (AutoFlash {ShortBridge}… · 等待串口)",
        TargetMode.Download =>
            $"WL83 下载模式  (AutoFlash {ShortBridge}…)",
        _ =>
            $"AutoFlash 恢复模式  ({ShortBridge}… · 支持一键直刷)",
    };
}

internal sealed record DownloadTarget(BoardTarget Target, UsbNode Port);

internal sealed record FlashOutcome(bool CaptureVerified, string RuntimeSerial);

internal sealed class NoDownloadPortException() : IOException(
    "已识别板载 AutoFlash 控制器，但未确认同板 WL83 下载口。本次未擦写，请检查供电和 USB 连接。");

internal sealed class AutoFlashEngine : IDisposable
{
    private const string BridgePrefix = @"USB\VID_1A86&PID_FE07\";
    private const string RuntimePrefix = @"USB\VID_303A&PID_4001\";
    private const string BoardHubPrefix = @"USB\VID_1A86&PID_8091\";
    private const string BridgeHubPort = "#USB(1)";
    private const string TargetHubPort = "#USB(2)";
    private const string BootPrefix = @"USB\VID_4C4A&PID_2942\";
    private static readonly Regex BridgeSerial = new(@"\AAF-[A-Fa-f0-9]{24}\z");
    private static readonly StringComparer IdComparer = StringComparer.OrdinalIgnoreCase;
    private static readonly Encoding Utf8 = new UTF8Encoding(false);

    private readonly OfflinePackage _pkg;
    private readonly string _sessionDir;
    private readonly string _bridgeExe;
    public string LogDirectory { get; }
    public string BackupRoot { get; }

    private sealed record Reply(int Code, string Output, string Error);

    public AutoFlashEngine(OfflinePackage pkg)
    {
        _pkg = pkg;
        string local = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "AngryCatFlasher");
        string sessionsRoot = Directory.CreateDirectory(Path.Combine(local, "session")).FullName;
        CleanStaleSessions(sessionsRoot);
        LogDirectory = Directory.CreateDirectory(Path.Combine(local, "logs")).FullName;
        BackupRoot = Directory.CreateDirectory(Path.Combine(local, "backup")).FullName;
        _sessionDir = Directory.CreateDirectory(Path.Combine(sessionsRoot, Guid.NewGuid().ToString("N"))).FullName;
        _bridgeExe = Path.Combine(_sessionDir, "autoflash_cli.exe");
        try
        {
            _pkg.ExtractVerifiedBridge(_bridgeExe);
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    private static void CleanStaleSessions(string sessionsRoot)
    {
        DateTime cutoff = DateTime.UtcNow.AddHours(-6);
        try
        {
            foreach (string dir in Directory.GetDirectories(sessionsRoot))
            {
                try
                {
                    if (Directory.GetLastWriteTimeUtc(dir) < cutoff)
                        Directory.Delete(dir, recursive: true);
                }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    public void Dispose()
    {
        try
        {
            if (Directory.Exists(_sessionDir))
                Directory.Delete(_sessionDir, recursive: true);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    public void WriteFileLog(string message)
    {
        try
        {
            string path = Path.Combine(LogDirectory, "flash-" + DateTime.Now.ToString("yyyyMMdd") + ".log");
            File.AppendAllText(path, DateTime.Now.ToString("HH:mm:ss.fff ") + message + Environment.NewLine, Utf8);
        }
        catch (IOException) { }
    }

    private static Reply Run(string file, string cwd, int timeout, Encoding encoding, params string[] args)
    {
        var settings = new ProcessStartInfo(file)
        {
            WorkingDirectory = cwd,
            CreateNoWindow = true,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = encoding,
            StandardErrorEncoding = encoding
        };
        foreach (string arg in args) settings.ArgumentList.Add(arg);
        using var process = Process.Start(settings) ?? throw new IOException("无法启动内置 AutoFlash 组件。");
        var output = process.StandardOutput.ReadToEndAsync();
        var error = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(timeout))
        {
            process.Kill(entireProcessTree: true);
            process.WaitForExit();
            throw new TimeoutException(Path.GetFileName(file) + " 操作超时。请保持 USB 连接并查看日志。");
        }
        return new Reply(process.ExitCode, output.GetAwaiter().GetResult(), error.GetAwaiter().GetResult());
    }

    private Reply Native(string action, params string[] parameters) =>
        Run(_bridgeExe, _sessionDir, 22000, Utf8, [action, .. parameters]);

    private JsonElement NativeJson(string action, params string[] parameters)
    {
        Reply result = Native(action, parameters);
        string output = result.Output.TrimStart('\uFEFF').Trim();
        if (output.Length == 0)
        {
            string detail = result.Error.Trim();
            throw new IOException(detail.Length > 0
                ? $"AutoFlash 操作失败（{action}）：{detail}"
                : $"AutoFlash 未返回结果（{action}，退出码 {result.Code}）。");
        }
        JsonDocument doc;
        try { doc = JsonDocument.Parse(output); }
        catch (JsonException)
        {
            string detail = result.Error.Trim();
            throw new IOException(detail.Length > 0
                ? $"AutoFlash 返回异常（{action}）：{detail}"
                : $"AutoFlash 返回了无法解析的结果（{action}，退出码 {result.Code}）。");
        }
        using (doc)
        {
            var value = doc.RootElement;
            if (result.Code != 0 || !value.TryGetProperty("ok", out var ok) || ok.ValueKind != JsonValueKind.True)
            {
                var reason = value.TryGetProperty("error", out var error) ? error.GetString() : action;
                if ((action == "enter-boot" || action == "recover-boot") &&
                    reason == "Target update device not verified under the same onboard USB Hub")
                    throw new NoDownloadPortException();
                throw new IOException("AutoFlash 操作失败：" + reason);
            }
            return value.Clone();
        }
    }

    private static bool Is(UsbNode node, string prefix) =>
        node.Id.StartsWith(prefix, StringComparison.OrdinalIgnoreCase);

    private static bool SamePort(UsbNode one, UsbNode two) =>
        IdComparer.Equals(one.Parent, two.Parent) &&
        one.Locations.Intersect(two.Locations, IdComparer).Any();

    private static bool IsBoardBridge(UsbNode bridge) =>
        bridge.Parent.StartsWith(BoardHubPrefix, StringComparison.OrdinalIgnoreCase) &&
        bridge.Locations.Any(path => path.EndsWith(BridgeHubPort, StringComparison.OrdinalIgnoreCase));

    private static bool IsBoardTargetPort(UsbNode bridge, UsbNode device) =>
        IsBoardBridge(bridge) && IdComparer.Equals(device.Parent, bridge.Parent) &&
        bridge.Locations.Any(path => path.EndsWith(BridgeHubPort, StringComparison.OrdinalIgnoreCase) &&
            device.Locations.Contains(path[..^BridgeHubPort.Length] + TargetHubPort, IdComparer));

    private static bool MatchesTargetPort(BoardTarget target, UsbNode device) =>
        target.Mode == TargetMode.Runtime && target.Device is { } runtime
            ? SamePort(runtime, device)
            : IsBoardTargetPort(target.Bridge, device);

    // Unlike CoverDeskFlasher, AI Workspace accepts ANY 6.2-inch runtime firmware on #USB(2)
    // (old Codex Pet jl-codex-5.14, AI Workspace, CoverDesk, Aquarium, Scenic, etc.).
    private static UsbNode? RunningDevice(IEnumerable<UsbNode> nodes, UsbNode bridge)
    {
        var runtimes = nodes.Where(n => Is(n, RuntimePrefix) && IdComparer.Equals(n.Parent, bridge.Parent)).ToArray();
        if (runtimes.Length != 1) return null;
        UsbNode runtime = runtimes[0];
        if (!Regex.IsMatch(runtime.Serial, @"^[A-Fa-f0-9]{16}$") || runtime.Locations.Length == 0) return null;
        return IsBoardTargetPort(bridge, runtime) ? runtime : null;
    }

    internal void VerifyBridgeExecutable()
    {
        var listed = NativeJson("list");
        _ = listed.GetProperty("count").GetInt32();
    }

    public BoardTarget? Identify()
    {
        var listed = NativeJson("list");
        int count = listed.GetProperty("count").GetInt32();
        if (count == 0) return null;
        if (count != 1)
            throw new IOException("检测到多块带 AutoFlash 的设备，请只连接要烧录的一台。");
        var entry = listed.GetProperty("devices")[0];
        string serial = entry.GetProperty("serial_number").GetString() ?? "";
        string id = entry.GetProperty("device_id").GetString() ?? "";
        bool bootVerified = entry.GetProperty("target_download_verified").GetBoolean();
        return IdentifyConnected(UsbProbe.Read(), id, serial, bootVerified);
    }

    internal static BoardTarget IdentifyConnected(UsbNode[] nodes, string bridgeId, string serial, bool bootVerified)
    {
        if (!Regex.IsMatch(bridgeId, @"\Adev_[a-f0-9]{12}\z") || !BridgeSerial.IsMatch(serial))
            throw new IOException("板载 AutoFlash 没有有效的设备身份。");
        var bridges = nodes.Where(n => Is(n, BridgePrefix)).ToArray();
        if (bridges.Length != 1 || !IdComparer.Equals(bridges[0].Serial, serial) || !IsBoardBridge(bridges[0]))
            throw new IOException("无法确认唯一的板载 AutoFlash，请只连接一台 6.2 英寸目标板。");
        UsbNode bridge = bridges[0];

        UsbNode[] boots = nodes.Where(n => Is(n, BootPrefix)).ToArray();
        if (boots.Length != 0)
        {
            if (!bootVerified || boots.Length != 1 || !IsBoardTargetPort(bridge, boots[0]) ||
                nodes.Any(n => Is(n, RuntimePrefix) && IdComparer.Equals(n.Parent, bridge.Parent)))
                throw new IOException("无法确认唯一的板载 WL83 下载口。请只连接要烧录的 Cover Desk。");
            return new BoardTarget(bridgeId, bridge, boots[0], TargetMode.Download, null);
        }

        if (bootVerified)
            throw new IOException("下载口正在变化，请等待重新识别。");
        var siblings = nodes.Where(n => Is(n, RuntimePrefix) && IdComparer.Equals(n.Parent, bridge.Parent)).ToArray();
        if (siblings.Length > 1 || (siblings.Length == 1 && !IsBoardTargetPort(bridge, siblings[0])))
            throw new IOException("无法确认板载 USB 目标端口，请检查设备。");

        UsbNode? runtime = RunningDevice(nodes, bridge);
        if (runtime is not null)
        {
            string? com = UsbProbe.FindRuntimeComPort(runtime.Id);
            return new BoardTarget(bridgeId, bridge, runtime, TargetMode.Runtime, com);
        }
        return new BoardTarget(bridgeId, bridge, null, TargetMode.AutoFlash, null);
    }

    private static UsbNode RequireDownload(BoardTarget target)
    {
        UsbNode[] nodes = UsbProbe.Read();
        var bridges = nodes.Where(n => Is(n, BridgePrefix)).ToArray();
        var boots = nodes.Where(n => Is(n, BootPrefix)).ToArray();
        if (boots.Length == 0)
            throw new IOException("WL83 下载口已断开，请检查供电和 USB 连接。");
        if (bridges.Length != 1 || !IdComparer.Equals(bridges[0].Id, target.Bridge.Id) ||
            !SamePort(target.Bridge, bridges[0]) || boots.Length != 1 ||
            !MatchesTargetPort(target, boots[0]) ||
            nodes.Any(n => Is(n, RuntimePrefix) && IdComparer.Equals(n.Parent, target.Bridge.Parent)))
            throw new IOException("唯一下载设备与刚才确认的 Cover Desk 不一致。");
        return boots[0];
    }

    private DownloadTarget RecoverMissingPort(BoardTarget expected, uint initial, Action<string> report)
    {
        if (expected.Mode != TargetMode.AutoFlash || expected.Device != null)
            throw new NoDownloadPortException();

        BoardTarget Bound(TargetMode mode)
        {
            var live = Identify();
            if (live == null || live.Mode != mode || live.BridgeId != expected.BridgeId ||
                !IdComparer.Equals(live.Bridge.Id, expected.Bridge.Id) || !SamePort(live.Bridge, expected.Bridge) ||
                (mode == TargetMode.AutoFlash && (live.Device != null || !UsbProbe.BridgeAlone(live.Bridge))) ||
                (mode == TargetMode.Download && (live.Device is not { } port ||
                    !Is(port, BootPrefix) || !MatchesTargetPort(expected, port))))
                throw new IOException("恢复期间 USB 连接已变化，已停止，未擦写。");
            return live;
        }

        void Check(JsonElement status, uint sequence, bool verified)
        {
            if (!IdComparer.Equals(status.GetProperty("device_id").GetString(), expected.BridgeId) ||
                status.GetProperty("busy").GetBoolean() || status.GetProperty("power_off").GetBoolean() ||
                status.GetProperty("boot_asserted").GetBoolean() ||
                status.GetProperty("target_download_verified").GetBoolean() != verified ||
                status.GetProperty("operation").GetUInt32() != sequence ||
                status.GetProperty("completed").GetUInt32() != sequence)
                throw new IOException("控制器状态已变化，恢复已停止，未擦写。");
        }

        Bound(TargetMode.AutoFlash);
        Check(NativeJson("status", expected.BridgeId), unchecked(initial + 1), false);
        report("未发现 WL83，正在复位同一块板。请保持 TF 卡和 USB 连接…");
        Check(NativeJson("restart", expected.BridgeId), unchecked(initial + 2), false);
        Thread.Sleep(5000);
        Bound(TargetMode.AutoFlash);
        Check(NativeJson("status", expected.BridgeId), unchecked(initial + 2), false);
        report("正在延长上电等待并重新确认下载口…");
        Check(NativeJson("recover-boot", expected.BridgeId), unchecked(initial + 3), true);
        var ready = Bound(TargetMode.Download);
        for (int i = 0; i < 12; i++)
        {
            Thread.Sleep(250);
            var live = Bound(TargetMode.Download);
            if (!IdComparer.Equals(ready.Device!.Id, live.Device!.Id) || !SamePort(ready.Device, live.Device))
                throw new IOException("WL83 下载口不稳定，已停止，未擦写。");
        }
        Check(NativeJson("status", expected.BridgeId), unchecked(initial + 3), true);
        report("已恢复并核对同板下载口。");
        return new DownloadTarget(ready, ready.Device!);
    }

    private DownloadTarget EnterBoot(BoardTarget expected, Action<string> report)
    {
        BoardTarget target = Identify() ?? throw new IOException("设备已断开。");
        if (target.Mode == TargetMode.Download || expected.Mode != target.Mode ||
            expected.BridgeId != target.BridgeId || !IdComparer.Equals(expected.Bridge.Id, target.Bridge.Id) ||
            !SamePort(expected.Bridge, target.Bridge) ||
            (expected.Device is { } device &&
             (target.Device is null || !IdComparer.Equals(device.Id, target.Device.Id) || !SamePort(device, target.Device))))
            throw new IOException("设备或 USB 接口已变化，请重新确认。");

        var before = NativeJson("status", target.BridgeId);
        if (!IdComparer.Equals(before.GetProperty("device_id").GetString(), target.BridgeId))
            throw new IOException("AutoFlash 身份已变化，请重新连接。");
        if (before.GetProperty("busy").GetBoolean() || before.GetProperty("target_download_verified").GetBoolean())
            throw new IOException("板载 AutoFlash 当前忙碌。");

        JsonElement result;
        try
        {
            result = NativeJson("enter-boot", target.BridgeId);
        }
        catch (NoDownloadPortException) when (target.Mode == TargetMode.AutoFlash)
        {
            return RecoverMissingPort(target, before.GetProperty("operation").GetUInt32(), report);
        }

        uint operation = result.GetProperty("operation").GetUInt32();
        if (!result.GetProperty("target_download_verified").GetBoolean() || result.GetProperty("busy").GetBoolean() ||
            operation == before.GetProperty("operation").GetUInt32() || operation != result.GetProperty("completed").GetUInt32())
            throw new IOException("没有确认本次操作进入烧录模式。");
        UsbNode port = RequireDownload(target);
        report(target.Mode == TargetMode.AutoFlash
            ? "已通过 AutoFlash 进入 WL83 下载模式，已核对同板下载口。"
            : "已通过 CH32 AutoFlash 切入 WL83 下载模式，并核对同板下载口。");
        return new DownloadTarget(target, port);
    }

    private (string Text, int Bytes, uint Dropped, uint Errors) ReadBootLog(string bridgeId)
    {
        Reply reply = Native("logs", bridgeId);
        int headerEnd = reply.Output.IndexOf('\n');
        if (reply.Code != 0 || headerEnd < 0)
            throw new IOException("固件已写入，但读取启动日志失败。");
        using var header = JsonDocument.Parse(reply.Output[..headerEnd].TrimStart('\uFEFF'));
        JsonElement fields = header.RootElement;
        if (!fields.GetProperty("ok").GetBoolean())
            throw new IOException("固件已写入，但读取启动日志失败。");
        return (reply.Output[(headerEnd + 1)..], fields.GetProperty("bytes").GetInt32(),
            fields.GetProperty("dropped").GetUInt32(), fields.GetProperty("errors").GetUInt32());
    }

    public FlashOutcome InstallFirmware(
        BoardTarget expected,
        IProgress<ProgressUpdate> progress,
        Action<string> uiLog,
        Action<bool>? setCancelable,
        CancellationToken ct)
    {
        void LogBoth(string msg)
        {
            WriteFileLog(msg);
            uiLog(msg);
        }

        ct.ThrowIfCancellationRequested();

        // CAT 4 不提供唯一构建号，不能按握手结果跳过写入。
        // WL83 比较备份和目标扇区，仅写入差异，随后完整回读。
        byte[] loader = _pkg.ReadVerifiedLoaderBytes();
        byte[] image = _pkg.ReadVerifiedImageBytes();
        LogBoth($"内置镜像校验通过：angry_cat.bin={image.Length} B，wl83loader.bin={loader.Length} B，build={_pkg.ShortBuild}。");

        // 2. Enter or reset WL83 download mode via onboard CH32 AutoFlash
        ct.ThrowIfCancellationRequested();
        setCancelable?.Invoke(false);
        ct.ThrowIfCancellationRequested();
        DownloadTarget download;
        if (expected.Mode == TargetMode.Download && expected.Device is { } existingBoot)
        {
            progress.Report(new ProgressUpdate("复位 WL83 下载口", "正在通过板载 AutoFlash 复位下载口…", 0.06, 0, 0, null));
            var status = NativeJson("status", expected.BridgeId);
            if (status.GetProperty("busy").GetBoolean() || !status.GetProperty("target_download_verified").GetBoolean() ||
                !IdComparer.Equals(status.GetProperty("device_id").GetString(), expected.BridgeId))
                throw new IOException("下载设备未就绪。");
            var fresh = NativeJson("enter-boot", expected.BridgeId);
            if (!fresh.GetProperty("target_download_verified").GetBoolean() || fresh.GetProperty("busy").GetBoolean() ||
                fresh.GetProperty("operation").GetUInt32() == status.GetProperty("operation").GetUInt32() ||
                fresh.GetProperty("operation").GetUInt32() != fresh.GetProperty("completed").GetUInt32())
                throw new IOException("下载口未完成复位。");
            var port = RequireDownload(expected);
            download = new DownloadTarget(expected, port);
            LogBoth("已复位同板 WL83 下载口。");
        }
        else
        {
            progress.Report(new ProgressUpdate("进入 WL83 下载模式", "正在通过板载 CH32 AutoFlash 切换下载模式…", 0.06, 0, 0, null));
            download = EnterBoot(expected, msg =>
            {
                LogBoth(msg);
                progress.Report(new ProgressUpdate("进入 WL83 下载模式", msg, 0.07, 0, 0, null));
            });
        }

        void Validate()
        {
            var actual = RequireDownload(download.Target);
            if (!IdComparer.Equals(actual.Id, download.Port.Id) || !SamePort(actual, download.Port))
                throw new IOException("下载设备已变化，请重新识别。");
        }

        var waiting = Stopwatch.StartNew();
        while (true)
        {
            try
            {
                Validate();
                BootDisk.Resolve(download.Port.Id);
                break;
            }
            catch (Exception ex) when ((ex is IOException or System.ComponentModel.Win32Exception) &&
                                       waiting.ElapsedMilliseconds < 9000)
            {
                Thread.Sleep(250);
            }
        }

        string backupDir = Directory.CreateDirectory(Path.Combine(
            BackupRoot,
            DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + download.Target.Bridge.Serial[3..11] + "-" + Guid.NewGuid().ToString("N")[..8]
        )).FullName;
        string backupFile = Path.Combine(backupDir, "before.bin");
        LogBoth($"开始 WL83 自动烧录（写前备份目录：{backupDir}）…");

        Wl83Flasher.Flash(download.Port.Id, loader, image, backupFile, Validate, (text, pct) =>
        {
            WriteFileLog($"{text} {pct}%");
            double overall = MapFlashProgress(text, pct);
            string stage = text.Contains("备份") ? "写前读取 16 MiB 备份"
                : text.Contains("写入差异") || text.Contains("扇区 0x") ? "写入 WL83 固件镜像"
                : text.Contains("回读") ? "逐字节回读校验 Flash"
                : text == "FLASH_VERIFY_OK" ? "Flash 逐字节校验通过"
                : "初始化 WL83 下载器";
            if (pct == 0 || pct == 100 || pct % 25 == 0 || text == "FLASH_VERIFY_OK" ||
                (text.Contains("瞬断") && !text.Contains("(1/5)")))
                uiLog($"{text} ({pct}%)");
            progress.Report(new ProgressUpdate(stage, $"{text} · {pct}%", overall, pct / 100.0, 0, null));
        });
        LogBoth($"DOWNLOAD_OK image={_pkg.Manifest.ImageSha256} backup={backupFile}");

        // 3. Restart via CH32 AutoFlash + verify UART boot log + confirm new COM port
        progress.Report(new ProgressUpdate("重启并校验启动日志", "正在退出下载模式并通过板载串口校验启动日志…", 0.94, 0, 0, null));
        string? previousSerial = download.Target.Mode == TargetMode.Runtime ? download.Target.Device!.Serial : null;
        var (captureVerified, runtimeNode, newComPort) = RestartAndVerify(download.Target, previousSerial, progress, LogBoth);

        // 4. 在同一物理端口核对实际应用。精确版本由整镜像回读和启动日志确认。
        progress.Report(new ProgressUpdate("确认新固件上线", $"核对 {newComPort} 的键鼠协议和 87 键布局…", 0.98, 0.5, 0, null));
        VerifyCat(runtimeNode.Serial);
        LogBoth($"CAT 4 握手成功，87 键，设备 {runtimeNode.Serial}，构建 {_pkg.ShortBuild}。");
        return new FlashOutcome(captureVerified, runtimeNode.Serial);
    }

    internal void VerifyCat(string serial)
    {
        var watch = Stopwatch.StartNew();
        Exception? last = null;
        do
        {
            try
            {
                var target = Identify();
                if (target is not { Mode: TargetMode.Runtime, Device: { } device, ComPort: { } port } ||
                    !IdComparer.Equals(device.Serial, serial) || AngryCatHost.Win32Serial.FindPort(serial) != port)
                    throw new IOException("未识别到原设备的键鼠串口。");
                using var link = new AngryCatHost.Win32Serial(port);
                if (link.Query("CAT?", "CAT ", 850) == "CAT 4" &&
                    link.Query("CAT PING", "CAT OK")?.Split(' ', StringSplitOptions.RemoveEmptyEntries)
                        is ["CAT", "OK", "87", _, _, _, _, _, _, _, _, _, _] &&
                    AngryCatHost.Win32Serial.FindPort(serial) == port)
                    return;
                throw new IOException("当前设备没有运行兼容的黑猫工位固件。");
            }
            catch (Exception ex) when (ex is IOException or TimeoutException or System.ComponentModel.Win32Exception)
            {
                last = ex;
                Thread.Sleep(350);
            }
        } while (watch.Elapsed < TimeSpan.FromSeconds(9));
        throw new IOException("键鼠握手失败，请核对设备和串口。" + last?.Message, last);
    }

    private static double MapFlashProgress(string text, int pct)
    {
        double f = Math.Clamp(pct / 100.0, 0, 1);
        if (text.Contains("备份")) return 0.10 + f * 0.25;
        if (text.Contains("写入差异") || text.Contains("扇区 0x")) return 0.35 + f * 0.37;
        if (text.Contains("回读镜像")) return 0.72 + f * 0.20;
        if (text == "FLASH_VERIFY_OK" || text.Contains("逐字节一致")) return 0.93;
        return 0.08;
    }

    private (bool CaptureVerified, UsbNode RuntimeNode, string ComPort) RestartAndVerify(
        BoardTarget target,
        string? writtenSerial,
        IProgress<ProgressUpdate> progress,
        Action<string> log)
    {
        var status = NativeJson("status", target.BridgeId);
        bool capture = status.GetProperty("log_capture_supported").GetBoolean();
        uint dropped = 0, errors = 0;
        if (capture)
        {
            for (int i = 0; i < 16; ++i)
            {
                var old = ReadBootLog(target.BridgeId);
                (dropped, errors) = (old.Dropped, old.Errors);
                if (old.Bytes == 0) break;
            }
        }

        var restart = NativeJson("restart", target.BridgeId);
        if (restart.GetProperty("busy").GetBoolean() || restart.GetProperty("target_download_verified").GetBoolean())
            throw new IOException("固件已写入，但还没有确认退出下载模式。");
        log("已通过板载 AutoFlash 重启设备，正在核对启动日志与 USB 重枚举…");

        var timer = Stopwatch.StartNew();
        var logCheck = new BootLogCheck(_pkg.Manifest.Stamp);
        TimeSpan? readyAt = null;
        TimeSpan inspectFor = TimeSpan.FromSeconds(30);
        TimeSpan bootLimit = TimeSpan.FromSeconds(28);
        TimeSpan enumerateGrace = TimeSpan.FromSeconds(35);

        uint startDropped = dropped, startErrors = errors;
        bool uartNoiseLogged = false;
        while (timer.Elapsed < (readyAt is { } r ? r + inspectFor + enumerateGrace : bootLimit + enumerateGrace))
        {
            if (capture)
            {
                var batch = ReadBootLog(target.BridgeId);
                if (batch.Dropped > dropped || batch.Errors > errors)
                {
                    if (!uartNoiseLogged)
                    {
                        uartNoiseLogged = true;
                        WriteFileLog($"UART_NOISE dropped={startDropped}->{batch.Dropped} errors={startErrors}->{batch.Errors}");
                    }
                }
                (dropped, errors) = (batch.Dropped, batch.Errors);
                logCheck.Add(batch.Text);
                if (readyAt is null && logCheck.Ready)
                {
                    readyAt = timer.Elapsed;
                    log($"启动日志已确认{_pkg.EditionTitle}构建 {_pkg.ShortBuild}、首帧/UI 与背光软启，继续观察稳定运行…");
                    progress.Report(new ProgressUpdate("验证运行稳定性", "已确认构建号、画面与背光，正在等待 USB 串口上线…", 0.96, 0.5, 0, null));
                }
                if (readyAt is null && timer.Elapsed >= bootLimit)
                {
                    if (errors == startErrors && dropped == startDropped)
                        throw new IOException($"固件已写入，但启动日志未在时限内确认{_pkg.EditionTitle}构建、画面和背光。");
                    if (logCheck.HasBuild) throw new IOException("本轮固件启动，但画面或背光尚未通过验证。");
                    log($"调试串口存在帧噪声（errors +{errors - startErrors}），改由原 USB 端口重枚举与键鼠协议核验…");
                    capture = false;
                    continue;
                }
                if (readyAt is null || timer.Elapsed - readyAt.Value < inspectFor || !logCheck.HasPower)
                {
                    if (batch.Bytes < 64 * 44) Thread.Sleep(80);
                    continue;
                }
            }

            UsbNode[] nodes = UsbProbe.Read();
            UsbNode? runtime = RunningDevice(nodes, target.Bridge);
            if (runtime is not null && MatchesTargetPort(target, runtime) &&
                (writtenSerial is null || IdComparer.Equals(runtime.Serial, writtenSerial)) &&
                nodes.Any(n => IdComparer.Equals(n.Id, target.Bridge.Id) && SamePort(n, target.Bridge)))
            {
                string? com = UsbProbe.FindRuntimeComPort(runtime.Id);
                if (com is not null)
                {
                    string noiseNote = (dropped > startDropped || errors > startErrors)
                        ? $"（忽略偶发调试串口帧噪声 +{errors - startErrors}）"
                        : "";
                    log(capture
                        ? $"RESTART_OK 已核对启动日志（构建 {_pkg.ShortBuild}、UI、背光、画面心跳={logCheck.HasPower}）与串口 {com}{noiseNote}。"
                        : $"已核对原 USB 端口重枚举与串口 {com}（板载日志捕获不可用）。");
                    return (capture, runtime, com);
                }
            }
            Thread.Sleep(110);
        }

        throw new IOException("固件已写入，但未确认设备在原 USB 端口完成重枚举并就绪串口。");
    }
}
