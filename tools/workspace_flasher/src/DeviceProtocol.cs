using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Microsoft.Win32.SafeHandles;

namespace AIWorkspaceFlasher;

internal sealed record DeviceIdentity(string Board, string Build, string Unit, bool Busy, string Error, bool UsbV2)
{
    public string ShortBuild => Build.Split('|') is { Length: >= 3 } p ? p[2] : Build;
    public string ShortUnit => Unit.Length >= 16 ? Unit[..16].ToUpperInvariant() : Unit.ToUpperInvariant();
}

internal sealed record ProgressUpdate(
    string Stage,
    string Detail,
    double OverallFraction,
    double FileFraction,
    double SpeedKBps,
    TimeSpan? Eta);

internal sealed record SyncResult(int Uploaded, int Skipped, int Total);

internal interface ISerialTransport : IDisposable
{
    string Exchange(string text, int timeoutMs);
    void WriteBytes(byte[] data, int length);
    string ReadLine(int timeoutMs);
    DeviceIdentity AskFw(string cmd, Dictionary<string, object>? fields = null, int timeoutMs = 10000);
}

internal static class DeviceProtocol
{
    private const string Board = OfflinePackage.Board;

    private static readonly uint[] Crc32Table = BuildCrc32Table();

    private static uint[] BuildCrc32Table()
    {
        var t = new uint[256];
        for (uint i = 0; i < 256; i++)
        {
            uint c = i;
            for (int bit = 0; bit < 8; bit++)
                c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
            t[i] = c;
        }
        return t;
    }

    public static uint Crc32(ReadOnlySpan<byte> bytes)
    {
        uint crc = uint.MaxValue;
        uint[] t = Crc32Table;
        foreach (byte b in bytes)
            crc = (crc >> 8) ^ t[(crc ^ b) & 0xffu];
        return ~crc;
    }

    public static DeviceIdentity ProbeDevice(string comPort)
    {
        using var port = new Win32SerialPort(comPort);
        return port.AskFw("fw_info", null, 5000);
    }

    public static DeviceIdentity InstallFirmware(
        string comPort,
        OfflinePackage pkg,
        IProgress<ProgressUpdate> progress,
        Action<string> log,
        CancellationToken ct,
        Func<string, ISerialTransport>? portFactory = null,
        Func<string, string?>? waitForRebootPort = null)
    {
        portFactory ??= name => new Win32SerialPort(name);
        waitForRebootPort ??= unit => WaitForDeviceAfterReboot(unit, pkg.Header.Build, progress, log, ct);

        byte[] fwPayload = pkg.ReadVerifiedFirmwarePayload();
        string unit;

        using (var port = portFactory(comPort))
        {
            var info = port.AskFw("fw_info", null, 5000);
            ValidateBoard(info);
            unit = info.Unit;
            log($"已识别设备 UID={info.ShortUnit}，当前版本={info.ShortBuild}，高速通道={(info.UsbV2 ? "支持" : "兼容模式")}");

            if (info.Build == pkg.Header.Build && info.UsbV2)
            {
                log("设备已是目标 AI 工作台固件，跳过固件写入。");
                return info;
            }
            if (info.Busy) throw new IOException("设备正在执行其他更新任务，请稍候重试。");

            if (info.UsbV2)
            {
                WriteFirmwareBinary(port, info, pkg, fwPayload, progress, log, ct);
            }
            else
            {
                WriteFirmwareJsonHex(port, pkg, fwPayload, progress, log, ct);
            }

            progress.Report(new ProgressUpdate("校验固件", "正在通知设备回读校验写入的固件…", 0.96, 1.0, 0, null));
            var verified = port.AskFw("fw_verify", null, 90000);
            if (!string.IsNullOrEmpty(verified.Error))
                throw new IOException("设备校验固件失败：" + DescribeFwError(verified.Error));
            log("设备端固件 SHA-256 校验通过，正在触发重启刷写…");

            progress.Report(new ProgressUpdate("触发重启", "正在写入系统并重启设备，请勿拔线或断电…", 0.98, 1.0, 0, null));
            var installing = port.AskFw("fw_install", null, 15000);
            if (!string.IsNullOrEmpty(installing.Error))
                throw new IOException("设备拒绝启动安装：" + DescribeFwError(installing.Error));
        }

        // Wait for device reboot and re-enumeration (WL83 NOR Flash erase+write+verify takes ~50-80s)
        progress.Report(new ProgressUpdate("等待设备刷写并重启", "设备正在擦写 Flash 并重启（约需 50–80 秒），请勿拔线或断电…", 0.99, 0, 0, null));
        log("已发送重启指令，正在等待设备刷写 Flash 并重新上线（最长等待 150 秒）…");
        string? newPort = waitForRebootPort(unit);
        if (newPort is null)
            throw new IOException("等待设备重启超时（150 秒）。若屏幕已亮起进入 AI 工作台，请点击「刷新设备」后点「仅校验/补齐 TF 素材」。");

        using var afterPort = portFactory(newPort);
        var fresh = afterPort.AskFw("fw_info", null, 6000);
        ValidateBoard(fresh);
        if (!string.Equals(fresh.Unit, unit, StringComparison.OrdinalIgnoreCase))
            throw new IOException("重启后检测到的设备 UID 不一致，已停止操作。");
        if (fresh.Build != pkg.Header.Build || !fresh.UsbV2)
            throw new IOException($"重启后固件版本未更新为目标版本（当前 {fresh.ShortBuild}），请检查 TF 卡与供电后重试。");

        log($"固件升级成功！已确认新版本 {fresh.ShortBuild}（高速 TF 同步已就绪，端口 {newPort}）。");
        return fresh;
    }

    private static void WriteFirmwareBinary(
        ISerialTransport port,
        DeviceIdentity info,
        OfflinePackage pkg,
        byte[] fwPayload,
        IProgress<ProgressUpdate> progress,
        Action<string> log,
        CancellationToken ct)
    {
        EnsureCardReady(port, out int maxChunk);
        int chunk = Math.Min(maxChunk, 16384);
        int offset = QueryResumeOffset(port, "FW", fwPayload);
        if (offset > 0) log($"检测到固件上传断点，将从 {offset / 1024} KiB 处续传。");

        long freeBytes = QueryFreeSpaceBytes(port);
        long needBytes = (fwPayload.Length - offset) + 262144L;
        if (freeBytes < needBytes)
            throw new IOException($"TF 卡剩余空间不足：固件暂存需要 {needBytes / 1048576.0:F1} MiB，当前剩余 {freeBytes / 1048576.0:F1} MiB。");

        void BeginAt(int pos)
        {
            var r = port.AskFw("fw_begin", new Dictionary<string, object>
            {
                ["board"] = Board,
                ["size"] = fwPayload.Length,
                ["sha256"] = pkg.Header.Sha256,
                ["binary"] = 1,
                ["offset"] = pos,
            }, 15000);
            if (!string.IsNullOrEmpty(r.Error))
                throw new IOException("无法启动固件传输：" + DescribeFwError(r.Error));
        }

        BeginAt(offset);
        var sw = Stopwatch.StartNew();
        long sentThisRun = 0;
        byte[] buf = new byte[chunk];
        int recoveries = 0;
        int curSize = chunk;

        while (offset < fwPayload.Length)
        {
            ct.ThrowIfCancellationRequested();
            int len = Math.Min(curSize, fwPayload.Length - offset);
            Buffer.BlockCopy(fwPayload, offset, buf, 0, len);
            uint crc = Crc32(buf.AsSpan(0, len));

            bool restarted = false;
            for (int attempt = 0; ; attempt++)
            {
                Expect(port.Exchange(FormattableString.Invariant($"TF FWCHUNK {offset} {len} {crc:x8}"), 8000), "TF READY");
                port.WriteBytes(buf, len);
                string ack = port.ReadLine(15000);
                if (ack == "ERR timeout" && recoveries++ < 2)
                {
                    var fresh = port.AskFw("fw_info", null, 5000);
                    if (fresh.Unit != info.Unit || fresh.Build != info.Build || !fresh.UsbV2 ||
                        QueryResumeOffset(port, "FW", fwPayload) != offset)
                        throw new IOException("固件传输断点恢复校验失败，请重试。");
                    curSize = chunk = Math.Min(chunk, 4096);
                    BeginAt(offset);
                    restarted = true;
                    break;
                }
                if (ack == "ERR checksum" && attempt < 2)
                {
                    curSize = Math.Max(1024, curSize >> 1);
                    continue;
                }
                Expect(ack, FormattableString.Invariant($"TF OK {offset + len}"));
                if (attempt == 0 && curSize < chunk) curSize = Math.Min(curSize * 2, chunk);
                break;
            }
            if (restarted) continue;

            offset += len;
            sentThisRun += len;
            double frac = (double)offset / fwPayload.Length;
            double kbps = sw.Elapsed.TotalSeconds > 0.2 ? (sentThisRun / 1024.0) / sw.Elapsed.TotalSeconds : 0;
            TimeSpan? eta = kbps > 1 ? TimeSpan.FromSeconds((fwPayload.Length - offset) / 1024.0 / kbps) : null;
            progress.Report(new ProgressUpdate(
                "写入离线固件（高速）",
                $"workspace.fxu · {offset / 1024} / {fwPayload.Length / 1024} KiB ({frac * 100:F1}%)",
                frac * 0.95, frac, kbps, eta));
        }
    }

    private static void WriteFirmwareJsonHex(
        ISerialTransport port,
        OfflinePackage pkg,
        byte[] fwPayload,
        IProgress<ProgressUpdate> progress,
        Action<string> log,
        CancellationToken ct)
    {
        log("当前固件未启用高速通道，自动使用标准模式写入固件（升级后素材将走高速通道）。");
        var begin = port.AskFw("fw_begin", new Dictionary<string, object>
        {
            ["board"] = Board,
            ["size"] = fwPayload.Length,
            ["sha256"] = pkg.Header.Sha256,
        }, 15000);
        if (!string.IsNullOrEmpty(begin.Error))
            throw new IOException("无法启动固件传输：" + DescribeFwError(begin.Error));

        const int chunk = 4096;
        var sw = Stopwatch.StartNew();
        for (int offset = 0; offset < fwPayload.Length; offset += chunk)
        {
            ct.ThrowIfCancellationRequested();
            int len = Math.Min(chunk, fwPayload.Length - offset);
            string hex = Convert.ToHexString(fwPayload, offset, len).ToLowerInvariant();
            var ack = port.AskFw("fw_write", new Dictionary<string, object>
            {
                ["offset"] = offset,
                ["data"] = hex,
            }, 20000);
            if (!string.IsNullOrEmpty(ack.Error))
                throw new IOException("固件分块写入失败：" + DescribeFwError(ack.Error));

            int done = offset + len;
            double frac = (double)done / fwPayload.Length;
            double kbps = sw.Elapsed.TotalSeconds > 0.2 ? (done / 1024.0) / sw.Elapsed.TotalSeconds : 0;
            TimeSpan? eta = kbps > 1 ? TimeSpan.FromSeconds((fwPayload.Length - done) / 1024.0 / kbps) : null;
            progress.Report(new ProgressUpdate(
                "写入离线固件（兼容模式）",
                $"workspace.fxu · {done / 1024} / {fwPayload.Length / 1024} KiB ({frac * 100:F1}%)",
                frac * 0.95, frac, kbps, eta));
        }
    }

    public static SyncResult SyncAssets(
        string comPort,
        OfflinePackage pkg,
        IProgress<ProgressUpdate> progress,
        Action<string> log,
        CancellationToken ct,
        Func<string, ISerialTransport>? portFactory = null)
    {
        portFactory ??= name => new Win32SerialPort(name);
        ISerialTransport port = portFactory(comPort);
        try
        {
            var info = port.AskFw("fw_info", null, 5000);
            ValidateBoard(info);
            if (info.Busy) throw new IOException("设备正在更新，暂不能同步素材。");
            if (!info.UsbV2) throw new IOException("当前设备固件不支持 AI 工作台素材同步，请先点击「一键安装固件并同步素材」。");

            EnsureCardReady(port, out int maxChunk);
            int chunkLimit = Math.Min(maxChunk, 32768);

            // 1. Stat all 145 assets to skip up-to-date files
            int skipped = 0;
            var missing = new List<(TfAssetItem Item, long OldSize)>();
            long peak = 0, growth = 0;
            for (int i = 0; i < pkg.Assets.Length; i++)
            {
                ct.ThrowIfCancellationRequested();
                var item = pkg.Assets[i];
                progress.Report(new ProgressUpdate(
                    "核对卡上现有素材",
                    $"检查 {i + 1}/{pkg.Assets.Length}：{item.Path}",
                    (double)(i + 1) / pkg.Assets.Length * 0.05, 0, 0, null));

                string stat = port.Exchange("TF STAT " + item.Path, 90000);
                if (stat == FormattableString.Invariant($"TF STAT OK {item.Size} {item.Sha256}"))
                {
                    skipped++;
                    continue;
                }
                var m = Regex.Match(stat, @"\ATF STAT OK ([0-9]{1,8}) [a-f0-9]{64}\z");
                if (stat != "TF STAT MISSING" && !m.Success)
                    throw new IOException($"校验素材 {item.Path} 失败（设备回复：{stat}）。");
                long oldSize = m.Success ? long.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture) : 0;
                missing.Add((item, oldSize));
                peak = Math.Max(peak, growth + item.Size + oldSize);
                growth += Math.Max(0, item.Size - oldSize) + 32768;
            }

            if (missing.Count == 0)
            {
                log($"全部 {pkg.Assets.Length} 个素材均已存在且 SHA-256 一致，无需重复写入。");
                progress.Report(new ProgressUpdate("同步完成", $"全部 {pkg.Assets.Length} 个素材校验一致", 1.0, 1.0, 0, TimeSpan.Zero));
                return new SyncResult(0, skipped, pkg.Assets.Length);
            }

            long totalToWrite = missing.Sum(x => (long)x.Item.Size);
            log($"核对完成：已有 {skipped} 个，待同步 {missing.Count} 个（共 {totalToWrite / 1048576.0:F1} MiB）。");

            // 2. Check free space
            long freeBytes = QueryFreeSpaceBytes(port);
            if (freeBytes < peak + 262144L)
            {
                var first = missing[0].Item;
                byte[] firstData = ReadVerifiedAsset(pkg, first);
                long resumed = QueryResumeOffset(port, first.Path, firstData);
                if (freeBytes + resumed < peak + 262144L)
                    throw new IOException(
                        $"TF 卡剩余空间不足：本次同步至少需要 {(peak + 262144L) / 1048576.0:F1} MiB，当前剩余 {freeBytes / 1048576.0:F1} MiB。");
            }

            // 3. Stream upload each missing file with resume + CRC32 + readback verification + USB drop auto-recovery
            long overallDone = 0;
            long bytesWrittenThisRun = 0;
            var sw = Stopwatch.StartNew();
            byte[] buf = new byte[chunkLimit];
            int uploaded = 0;
            int usbReconnects = 0;

            var probedDirs = new HashSet<string>(StringComparer.Ordinal);
            for (int idx = 0; idx < missing.Count; idx++)
            {
                ct.ThrowIfCancellationRequested();
                var (item, _) = missing[idx];
                byte[] data = ReadVerifiedAsset(pkg, item);
                int slash = item.Path.LastIndexOf('/');
                string dirKey = slash >= 0 ? item.Path[..slash] : "";
                long fileStartOverall = overallDone;
                long fileStartWritten = bytesWrittenThisRun;

                try
                {
                    int offset = probedDirs.Add(dirKey) ? QueryResumeOffset(port, item.Path, data) : 0;
                    if (offset > 0)
                    {
                        log($"断点续传 {item.Path}（已传 {offset / 1024} / {item.Size / 1024} KiB）");
                        overallDone += offset;
                    }

                    void BeginAt(int pos)
                    {
                        string cmd = FormattableString.Invariant($"TF START {item.Path} {item.Size} {item.Sha256} {pos}");
                        Expect(port.Exchange(cmd, 15000), "TF BEGIN OK");
                    }

                    BeginAt(offset);
                    int recoveries = 0;
                    int curSize = chunkLimit;

                    while (offset < item.Size)
                    {
                        ct.ThrowIfCancellationRequested();
                        int len = Math.Min(curSize, item.Size - offset);
                        Buffer.BlockCopy(data, offset, buf, 0, len);
                        uint crc = Crc32(buf.AsSpan(0, len));

                        bool restarted = false;
                        for (int attempt = 0; ; attempt++)
                        {
                            string req = FormattableString.Invariant($"TF CHUNK {offset} {len} {crc:x8}");
                            Expect(port.Exchange(req, 6000), "TF READY");
                            port.WriteBytes(buf, len);
                            string ack = port.ReadLine(15000);
                            if (ack == "ERR timeout" && recoveries++ < 2)
                            {
                                var fresh = port.AskFw("fw_info", null, 5000);
                                if (fresh.Unit != info.Unit || fresh.Build != info.Build || !fresh.UsbV2 ||
                                    QueryResumeOffset(port, item.Path, data) != offset)
                                    throw new IOException($"素材 {item.Path} 断点恢复校验失败，请重新连接后继续。");
                                curSize = chunkLimit = Math.Min(chunkLimit, 4096);
                                BeginAt(offset);
                                restarted = true;
                                break;
                            }
                            if (ack == "ERR checksum" && attempt < 2)
                            {
                                curSize = Math.Max(1024, curSize >> 1);
                                continue;
                            }
                            Expect(ack, FormattableString.Invariant($"TF OK {offset + len}"));
                            if (attempt == 0 && curSize < chunkLimit) curSize = Math.Min(curSize * 2, chunkLimit);
                            break;
                        }
                        if (restarted) continue;

                        offset += len;
                        overallDone += len;
                        bytesWrittenThisRun += len;

                        double fileFrac = (double)offset / item.Size;
                        double overallFrac = 0.05 + 0.95 * ((double)overallDone / totalToWrite);
                        double kbps = sw.Elapsed.TotalSeconds > 0.3 ? (bytesWrittenThisRun / 1024.0) / sw.Elapsed.TotalSeconds : 0;
                        TimeSpan? eta = kbps > 1 ? TimeSpan.FromSeconds((totalToWrite - overallDone) / 1024.0 / kbps) : null;
                        progress.Report(new ProgressUpdate(
                            $"正在同步素材 ({idx + 1}/{missing.Count})",
                            $"{item.Path} · {offset / 1024} / {item.Size / 1024} KiB",
                            overallFrac, fileFrac, kbps, eta));
                    }

                    progress.Report(new ProgressUpdate(
                        $"正在提交校验 ({idx + 1}/{missing.Count})",
                        $"保存并回读 {item.Path}…",
                        0.05 + 0.95 * ((double)overallDone / totalToWrite), 1.0,
                        sw.Elapsed.TotalSeconds > 0.3 ? (bytesWrittenThisRun / 1024.0) / sw.Elapsed.TotalSeconds : 0, null));

                    Expect(port.Exchange("TF COMMIT", 120000), "TF COMMITTED");
                    uploaded++;
                    log($"[{uploaded}/{missing.Count}] 已写入并校验：{item.Path}");
                }
                catch (OperationCanceledException)
                {
                    // Leave partial stage on SD card so the next run resumes from offset.
                    throw;
                }
                catch (Exception ex) when (ex is Win32Exception or TimeoutException && usbReconnects < 3 && port is Win32SerialPort)
                {
                    usbReconnects++;
                    overallDone = fileStartOverall;
                    bytesWrittenThisRun = fileStartWritten;
                    log($"⚠️ 传输 {item.Path} 时检测到 USB 瞬断（{ex.Message}），正在自动等待设备重连续传（第 {usbReconnects}/3 次）…");
                    try { port.Dispose(); } catch { }
                    string? recoveredPort = WaitForDeviceAfterReboot(info.Unit, info.Build, progress, log, ct, maxWaitMs: 30000);
                    if (recoveredPort is null)
                        throw new IOException($"USB 断开后 30 秒内未检测到设备重新上线，已暂停于 {item.Path}（下次可断点续传）。", ex);
                    port = portFactory(recoveredPort);
                    EnsureCardReady(port, out int newMax);
                    chunkLimit = Math.Min(Math.Min(chunkLimit, newMax), 32768);
                    probedDirs.Remove(dirKey);
                    idx--; // retry current file
                }
            }

            progress.Report(new ProgressUpdate("全部完成", $"共 {pkg.Assets.Length} 个素材全部校验通过", 1.0, 1.0, 0, TimeSpan.Zero));
            return new SyncResult(uploaded, skipped, pkg.Assets.Length);
        }
        finally
        {
            port.Dispose();
        }
    }

    public static void WipeAssets(string comPort, OfflinePackage pkg, Action<string> log, CancellationToken ct)
    {
        using var port = new Win32SerialPort(comPort);
        var info = port.AskFw("fw_info", null, 5000);
        ValidateBoard(info);
        EnsureCardReady(port, out _);
        int deleted = 0;
        foreach (var item in pkg.Assets)
        {
            ct.ThrowIfCancellationRequested();
            Expect(port.Exchange("TF DEL " + item.Path, 15000), "TF DELETED");
            deleted++;
        }
        long freeAfter = QueryFreeSpaceBytes(port);
        log($"已清空 TF 卡全部 {deleted} 个旧素材，当前可用空间 {freeAfter / 1048576.0:F1} MiB。");
    }

    private static byte[] ReadVerifiedAsset(OfflinePackage pkg, TfAssetItem item) =>
        pkg.ReadVerifiedAssetBytes(item);

    private static void EnsureCardReady(ISerialTransport port, out int maxChunk)
    {
        var sw = Stopwatch.StartNew();
        for (int attempt = 0; ; attempt++)
        {
            string info;
            try { info = port.Exchange("TF INFO", 4000); }
            catch (TimeoutException) when (attempt < 2) { continue; }
            catch (TimeoutException)
            {
                throw new IOException("设备未响应高速 TF 同步握手（TF INFO），请确认已升级至支持同步的固件。");
            }
            var m = Regex.Match(info, @"\ATF INFO 1 ([1-9][0-9]{0,5}) ([01])\z");
            if (!m.Success) throw new IOException("设备未返回有效 TF 状态：" + info);
            maxChunk = int.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture);
            if (m.Groups[2].Value == "1") return;
            if (sw.ElapsedMilliseconds >= 4000)
                throw new IOException("未检测到可用 TF 卡。请确认已插入 FAT32 格式 TF 卡并重启设备后重试。");
            Thread.Sleep(300);
        }
    }

    private static long QueryFreeSpaceBytes(ISerialTransport port)
    {
        string reply = port.Exchange("TF SPACE", 30000);
        var m = Regex.Match(reply, @"\ATF SPACE ([0-9]{1,10})\z");
        if (!m.Success) throw new IOException("无法读取 TF 卡剩余空间：" + reply);
        return long.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture) * 1024L;
    }

    private static int QueryResumeOffset(ISerialTransport port, string path, byte[] data)
    {
        string stat = port.Exchange("TF PART " + path, 90000);
        if (stat == "TF STAT MISSING") return 0;
        var m = Regex.Match(stat, @"\ATF STAT OK ([0-9]{1,8}) ([a-f0-9]{64})\z");
        if (!m.Success) return 0;
        int size = int.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture);
        if (size <= 0 || size > data.Length) return 0;
        string actual = Convert.ToHexString(SHA256.HashData(data.AsSpan(0, size))).ToLowerInvariant();
        return actual == m.Groups[2].Value ? size : 0;
    }

    private sealed class DeviceUpgradeFailedException(string message) : IOException(message);

    private static string? WaitForDeviceAfterReboot(
        string expectedUnit,
        string expectedBuild,
        IProgress<ProgressUpdate> progress,
        Action<string> log,
        CancellationToken ct,
        int maxWaitMs = 150000)
    {
        var sw = Stopwatch.StartNew();
        bool sawOffline = false;
        bool loggedBusyHint = false;
        int lastLoggedSec = -1;
        int lastDiagSec = -20;

        while (sw.ElapsedMilliseconds < maxWaitMs)
        {
            ct.ThrowIfCancellationRequested();
            int sec = (int)sw.Elapsed.TotalSeconds;
            if (sec != lastLoggedSec)
            {
                lastLoggedSec = sec;
                string phase = sawOffline ? "设备正在刷写 Flash 并重启" : "设备正在校验并准备重启";
                progress.Report(new ProgressUpdate(
                    "等待设备刷写并重启",
                    $"{phase}，已等待 {sec} 秒（通常需 20–60 秒），请勿拔线或断电…",
                    0.99, Math.Min(0.99, sec / 60.0), 0, null));
            }

            // Give the board a short grace window right after fw_install before probing
            if (sw.ElapsedMilliseconds < 4000)
            {
                Thread.Sleep(500);
                continue;
            }

            var devs = UsbDiscovery.ListDevices();
            bool matchedAny = false;
            foreach (var dev in devs)
            {
                if (!expectedUnit.StartsWith(dev.Serial, StringComparison.OrdinalIgnoreCase)) continue;
                matchedAny = true;
                try
                {
                    using var p = new Win32SerialPort(dev.ComPort, openTimeoutMs: 1500);
                    DeviceIdentity? id = null;
                    for (int q = 0; q < 2 && id is null; q++)
                    {
                        try { id = p.AskFw("fw_info", null, 2500); }
                        catch (TimeoutException) when (q == 0) { Thread.Sleep(200); }
                    }
                    if (id is null) continue;
                    if (id.Board != Board || !string.Equals(id.Unit, expectedUnit, StringComparison.OrdinalIgnoreCase))
                        continue;
                    if (!string.IsNullOrEmpty(id.Error))
                        throw new DeviceUpgradeFailedException("设备升级失败：" + DescribeFwError(id.Error));
                    if (id.Build == expectedBuild && id.UsbV2)
                    {
                        log($"检测到目标设备已在 {dev.ComPort} 重启上线（耗时 {sec} 秒，版本 {id.ShortBuild}）。");
                        return dev.ComPort;
                    }
                    // Old firmware is still handing off to the loader before rebooting.
                    if (!sawOffline && sec < 25)
                        continue;
                    // Rebooted back into old firmware after offline period.
                    if (sawOffline && !id.Busy)
                        return dev.ComPort;
                }
                catch (DeviceUpgradeFailedException)
                {
                    throw;
                }
                catch (IOException ioEx)
                {
                    if (!loggedBusyHint && ioEx.Message.Contains("被占用", StringComparison.Ordinal))
                    {
                        loggedBusyHint = true;
                        log($"[{sec}s] 提示：{ioEx.Message}（将持续等待端口释放…）");
                    }
                }
                catch (Exception ex)
                {
                    if (sec - lastDiagSec >= 20)
                    {
                        lastDiagSec = sec;
                        log($"[{sec}s] 探测 {dev.ComPort} 暂未就绪：{ex.GetType().Name}: {ex.Message}");
                    }
                }
            }
            if (!matchedAny && !sawOffline)
            {
                sawOffline = true;
                log($"[{sec}s] 设备已进入 UBOOT 离线刷写 Flash，请保持供电等待重新上线…");
            }
            Thread.Sleep(800);
        }
        return null;
    }

    private static void ValidateBoard(DeviceIdentity info)
    {
        if (info.Board != Board || !Regex.IsMatch(info.Unit, @"\A[0-9a-f]{32}\z"))
            throw new IOException("所选设备不是 Cover Desk 6.2 英寸触摸款（chipmoe-62-ac7922af-sd0b）。");
        if (!string.IsNullOrEmpty(info.Error))
            throw new IOException("设备报告错误：" + DescribeFwError(info.Error));
    }

    private static string DescribeFwError(string err) => err switch
    {
        "sd_unavailable" => "内置 TF 卡不可写或未插入（请确认 FAT32 格式 TF 卡）。",
        "checksum" => "设备回读校验失败。",
        "loader_rejected" => "设备引导升级器拒绝了升级包。",
        "busy" => "设备正忙，请稍候。",
        _ => err,
    };

    private static void Expect(string actual, string expected)
    {
        if (actual != expected)
            throw new IOException($"设备回复异常（预期 {expected}，实际 {actual}）。");
    }

    internal static void RunMockProtocolSelfTest(OfflinePackage pkg)
    {
        var mockState = new MockDeviceState(pkg.Header.Build);
        var noProgress = new Progress<ProgressUpdate>(_ => { });
        var logs = new List<string>();
        var id = InstallFirmware("COM0", pkg, noProgress, logs.Add, CancellationToken.None,
            _ => new MockSerialTransport(mockState),
            _ => { mockState.RebootToNewFirmware(); return "COM0"; });
        if (id.Build != pkg.Header.Build || !id.UsbV2)
            throw new InvalidOperationException("模拟固件升级未切换到目标构建号。");

        // Pre-seed 1st asset to verify skip path, and verify remaining assets upload cleanly
        mockState.SeedExistingAsset(pkg.Assets[0], pkg.ReadVerifiedAssetBytes(pkg.Assets[0]));
        var res = SyncAssets("COM0", pkg, noProgress, logs.Add, CancellationToken.None,
            _ => new MockSerialTransport(mockState));
        if (res.Skipped != 1 || res.Uploaded != pkg.Assets.Length - 1 || res.Total != pkg.Assets.Length)
            throw new InvalidOperationException($"模拟素材同步计数异常：{res}");
    }

    private sealed class MockDeviceState
    {
        public readonly string TargetBuild;
        public string CurrentBuild = $"FRENIXUSB|{Board}|00000000000000000000|";
        public readonly string Unit = "500317791065a91cffb599134883fff8";
        public readonly Dictionary<string, byte[]> Files = new(StringComparer.Ordinal);
        public byte[]? PendingFw;
        public string PendingFwSha = "";

        public MockDeviceState(string targetBuild) => TargetBuild = targetBuild;
        public void RebootToNewFirmware() => CurrentBuild = TargetBuild;
        public void SeedExistingAsset(TfAssetItem item, byte[] data) => Files[item.Path] = data;
    }

    private sealed class MockSerialTransport : ISerialTransport
    {
        private readonly MockDeviceState _s;
        private readonly Queue<string> _replies = new();
        private MemoryStream? _stage;
        private string? _stagePath;
        private int _stageSize;
        private string? _stageSha;
        private int _expectLen;
        private uint _expectCrc;

        public MockSerialTransport(MockDeviceState state) => _s = state;

        public DeviceIdentity AskFw(string cmd, Dictionary<string, object>? fields = null, int timeoutMs = 10000)
        {
            if (cmd == "fw_begin")
            {
                _stage = new MemoryStream();
                _stageSize = Convert.ToInt32(fields!["size"], CultureInfo.InvariantCulture);
                _stageSha = (string)fields["sha256"];
            }
            else if (cmd == "fw_verify")
            {
                byte[] data = _stage!.ToArray();
                string actual = Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();
                if (data.Length != _stageSize || actual != _stageSha)
                    return new DeviceIdentity(Board, _s.CurrentBuild, _s.Unit, false, "checksum", true);
                _s.PendingFw = data;
                _s.PendingFwSha = actual;
            }
            else if (cmd == "fw_install")
            {
                if (_s.PendingFw is null)
                    return new DeviceIdentity(Board, _s.CurrentBuild, _s.Unit, false, "unverified", true);
            }
            return new DeviceIdentity(Board, _s.CurrentBuild, _s.Unit, false, "", true);
        }

        public string Exchange(string text, int timeoutMs)
        {
            if (text == "TF INFO") return "TF INFO 1 16384 1";
            if (text == "TF SPACE") return "TF SPACE 2097152";
            if (text.StartsWith("TF PART ", StringComparison.Ordinal)) return "TF STAT MISSING";
            if (text.StartsWith("TF STAT ", StringComparison.Ordinal))
            {
                string p = text[8..];
                if (!_s.Files.TryGetValue(p, out var data)) return "TF STAT MISSING";
                string h = Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();
                return FormattableString.Invariant($"TF STAT OK {data.Length} {h}");
            }
            if (text.StartsWith("TF START ", StringComparison.Ordinal))
            {
                var parts = text.Split(' ');
                _stagePath = parts[2];
                _stageSize = int.Parse(parts[3], CultureInfo.InvariantCulture);
                _stageSha = parts[4];
                _stage = new MemoryStream();
                return "TF BEGIN OK";
            }
            if (text.StartsWith("TF FWCHUNK ", StringComparison.Ordinal) || text.StartsWith("TF CHUNK ", StringComparison.Ordinal))
            {
                var parts = text.Split(' ');
                _expectLen = int.Parse(parts[3], CultureInfo.InvariantCulture);
                _expectCrc = uint.Parse(parts[4], NumberStyles.HexNumber, CultureInfo.InvariantCulture);
                return "TF READY";
            }
            if (text == "TF COMMIT")
            {
                byte[] data = _stage!.ToArray();
                string h = Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();
                if (data.Length != _stageSize || h != _stageSha) return "ERR checksum";
                _s.Files[_stagePath!] = data;
                return "TF COMMITTED";
            }
            return "ERR command or job";
        }

        public void WriteBytes(byte[] data, int length)
        {
            if (length != _expectLen || Crc32(data.AsSpan(0, length)) != _expectCrc)
            {
                _replies.Enqueue("ERR checksum");
                return;
            }
            _stage!.Write(data, 0, length);
            _replies.Enqueue(FormattableString.Invariant($"TF OK {_stage.Length}"));
        }

        public string ReadLine(int timeoutMs) => _replies.Dequeue();
        public void Dispose() => _stage?.Dispose();
    }

    internal sealed class Win32SerialPort : ISerialTransport
    {
        [StructLayout(LayoutKind.Sequential)]
        private struct Dcb
        {
            public uint Length, Baud, Flags;
            public ushort Reserved, XonLimit, XoffLimit;
            public byte ByteSize, Parity, StopBits, Xon, Xoff, Error, Eof, Evt;
            public ushort Reserved1;
        }
        [StructLayout(LayoutKind.Sequential)]
        private struct Timeouts { public uint Interval, ReadMultiplier, ReadConstant, WriteMultiplier, WriteConstant; }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
        private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr attrs, uint disposition, uint flags, IntPtr template);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetCommState(SafeFileHandle f, ref Dcb dcb);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetCommState(SafeFileHandle f, ref Dcb dcb);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetCommTimeouts(SafeFileHandle f, ref Timeouts t);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool PurgeComm(SafeFileHandle f, uint flags);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool EscapeCommFunction(SafeFileHandle f, uint function);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool ReadFile(SafeFileHandle f, [Out] byte[] b, int length, out int read, IntPtr ov);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool WriteFile(SafeFileHandle f, byte[] b, int length, out int written, IntPtr ov);

        private readonly SafeFileHandle _handle;
        private readonly byte[] _rx = new byte[512];
        private int _pos, _count;
        private int _nextId = Random.Shared.Next(1, 500000);

        public Win32SerialPort(string comName, int openTimeoutMs = 12000)
        {
            if (!Regex.IsMatch(comName, @"\ACOM[0-9]+\z"))
                throw new IOException("无效的串口名：" + comName);

            var timer = Stopwatch.StartNew();
            while (true)
            {
                _handle = CreateFileW(@"\\.\" + comName, 0xc0000000, 0, IntPtr.Zero, 3, 0, IntPtr.Zero);
                if (!_handle.IsInvalid) break;
                int err = Marshal.GetLastWin32Error();
                _handle.Dispose();
                if (err is not (5 or 32)) throw new Win32Exception(err);
                if (timer.ElapsedMilliseconds >= openTimeoutMs)
                    throw new IOException($"串口 {comName} 被占用，请先关闭其他串口程序后重试（本工具已尝试自动暂停整合驱动）。");
                Thread.Sleep(250);
            }

            try
            {
                var dcb = new Dcb { Length = (uint)Marshal.SizeOf<Dcb>() };
                Check(GetCommState(_handle, ref dcb));
                dcb.Baud = 460800; dcb.ByteSize = 8; dcb.Parity = 0; dcb.StopBits = 0;
                dcb.Flags = 1u | (1u << 4) | (1u << 12);
                Check(SetCommState(_handle, ref dcb));
                var t = new Timeouts { Interval = uint.MaxValue, ReadMultiplier = uint.MaxValue, ReadConstant = 150, WriteConstant = 5000 };
                Check(SetCommTimeouts(_handle, ref t));
                Check(PurgeComm(_handle, 12));
                Check(EscapeCommFunction(_handle, 5)); // SETDTR
                Check(EscapeCommFunction(_handle, 3)); // SETRTS
                // Let the device's USB CDC task process DTR session transition before first command.
                Thread.Sleep(250);
            }
            catch
            {
                _handle.Dispose();
                throw;
            }
        }

        private static void Check(bool ok) { if (!ok) throw new Win32Exception(Marshal.GetLastWin32Error()); }

        public void WriteBytes(byte[] data, int length)
        {
            Check(WriteFile(_handle, data, length, out int written, IntPtr.Zero));
            if (written != length) throw new IOException("串口写入未完成，请检查 USB 数据线。");
        }

        public string Exchange(string text, int timeoutMs)
        {
            byte[] bytes = Encoding.ASCII.GetBytes(text + "\n");
            WriteBytes(bytes, bytes.Length);
            var timer = Stopwatch.StartNew();
            while (true)
            {
                int rem = timeoutMs - (int)timer.ElapsedMilliseconds;
                if (rem <= 0) throw new TimeoutException("等待设备串口回复超时。");
                string line = ReadLine(rem);
                // Ignore asynchronous JSON events (e.g. {"type":"hello"...}) emitted on DTR connect
                if (line.StartsWith('{')) continue;
                return line;
            }
        }

        public DeviceIdentity AskFw(string cmd, Dictionary<string, object>? fields = null, int timeoutMs = 10000)
        {
            int reqId = Interlocked.Increment(ref _nextId);
            var payload = fields is null ? new Dictionary<string, object>() : new Dictionary<string, object>(fields);
            payload["type"] = cmd;
            payload["id"] = reqId;
            byte[] raw = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(payload) + "\n");
            WriteBytes(raw, raw.Length);

            var timer = Stopwatch.StartNew();
            while (true)
            {
                int rem = timeoutMs - (int)timer.ElapsedMilliseconds;
                if (rem <= 0) break;
                string line = ReadLine(rem);
                if (!line.StartsWith('{')) continue;
                try
                {
                    using var doc = JsonDocument.Parse(line);
                    var r = doc.RootElement;
                    if (r.TryGetProperty("type", out var t) && t.GetString() == "fw_ack" &&
                        r.TryGetProperty("id", out var idEl) && idEl.TryGetInt32(out int idVal) && idVal == reqId)
                    {
                        string board = r.TryGetProperty("board", out var b) ? b.GetString() ?? "" : "";
                        string build = r.TryGetProperty("build", out var bd) ? bd.GetString() ?? "" : "";
                        string unit = r.TryGetProperty("unit", out var u) ? u.GetString() ?? "" : "";
                        bool busy = r.TryGetProperty("busy", out var bs) && bs.GetInt32() != 0;
                        string err = r.TryGetProperty("error", out var e) ? e.GetString() ?? "" : "";
                        bool usbV2 = r.TryGetProperty("usbV2", out var v2) && v2.TryGetInt32(out int v2v) && v2v == 1;
                        return new DeviceIdentity(board, build, unit, busy, err, usbV2);
                    }
                }
                catch (JsonException) { }
            }
            throw new TimeoutException($"等待设备响应 {cmd} 超时。请确认设备已运行 Cover Desk / AI 工作台等官方固件。");
        }

        public string ReadLine(int timeoutMs)
        {
            var timer = Stopwatch.StartNew();
            var sb = new StringBuilder();
            while (timer.ElapsedMilliseconds < timeoutMs)
            {
                if (_pos == _count)
                {
                    Check(ReadFile(_handle, _rx, _rx.Length, out _count, IntPtr.Zero));
                    _pos = 0;
                    if (_count == 0) continue;
                }
                char c = (char)_rx[_pos++];
                if (c == '\n') return sb.ToString().TrimEnd('\r');
                if (sb.Length >= 1024) throw new IOException("设备串口回复过长。");
                sb.Append(c);
            }
            throw new TimeoutException("等待设备串口回复超时。");
        }

        public void Dispose()
        {
            if (!_handle.IsInvalid) EscapeCommFunction(_handle, 6); // CLRDTR
            _handle.Dispose();
        }
    }
}
