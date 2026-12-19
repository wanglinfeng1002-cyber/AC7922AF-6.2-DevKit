using System.IO;
using System.Windows;

namespace AIWorkspaceFlasher;

public partial class App : Application
{
    private Mutex? _singleInstance;

    protected override void OnStartup(StartupEventArgs e)
    {
        if (e.Args.Length >= 1 && string.Equals(e.Args[0], "--list", StringComparison.OrdinalIgnoreCase))
        {
            string? reportPath = e.Args.Length >= 2 ? e.Args[1] : null;
            var devs = UsbDiscovery.ListDevices();
            string text = string.Join(Environment.NewLine, devs.Select(d => $"{d.ComPort}\t{d.Serial}\t{d.DeviceId}"));
            if (!string.IsNullOrWhiteSpace(reportPath))
                File.WriteAllText(reportPath, text + Environment.NewLine);
            Shutdown(0);
            return;
        }

        if (e.Args.Length >= 1 && string.Equals(e.Args[0], "--self-test", StringComparison.OrdinalIgnoreCase))
        {
            string? reportPath = e.Args.Length >= 2 ? e.Args[1] : null;
            try
            {
                string summary = OfflinePackage.RunSelfTest(AppContext.BaseDirectory);
                if (!string.IsNullOrWhiteSpace(reportPath))
                    File.WriteAllText(reportPath, summary);
                Shutdown(0);
            }
            catch (Exception ex)
            {
                if (!string.IsNullOrWhiteSpace(reportPath))
                    File.WriteAllText(reportPath, "FAIL: " + ex);
                else
                    Console.Error.WriteLine("SELF_TEST_FAIL: " + ex);
                Shutdown(1);
            }
            return;
        }

        if (e.Args.Length >= 2 && (string.Equals(e.Args[0], "--flash", StringComparison.OrdinalIgnoreCase) ||
                                    string.Equals(e.Args[0], "--sync-only", StringComparison.OrdinalIgnoreCase) ||
                                    string.Equals(e.Args[0], "--wipe-and-sync", StringComparison.OrdinalIgnoreCase)))
        {
            bool installFw = string.Equals(e.Args[0], "--flash", StringComparison.OrdinalIgnoreCase) ||
                             string.Equals(e.Args[0], "--wipe-and-sync", StringComparison.OrdinalIgnoreCase);
            bool wipeFirst = string.Equals(e.Args[0], "--wipe-and-sync", StringComparison.OrdinalIgnoreCase);
            string targetPort = e.Args[1];
            string? logFile = e.Args.Length >= 3 ? e.Args[2] : null;
            var lines = new List<string>();
            void WriteLog(string msg)
            {
                string line = $"[{DateTime.Now:HH:mm:ss}] {msg}";
                lines.Add(line);
                if (!string.IsNullOrWhiteSpace(logFile))
                    File.AppendAllText(logFile, line + Environment.NewLine);
            }
            try
            {
                using var pkg = OfflinePackage.Load(AppContext.BaseDirectory);
                WriteLog($"CLI start mode={e.Args[0]} port={targetPort} build={pkg.ShortBuild} assets={pkg.Assets.Length}");
                string lastStage = "";
                int lastPct = -1;
                var progress = new Progress<ProgressUpdate>(p =>
                {
                    int pct = (int)Math.Floor(p.OverallFraction * 100);
                    if (p.Stage != lastStage || pct >= lastPct + 5)
                    {
                        lastStage = p.Stage;
                        lastPct = pct;
                        WriteLog($"PROGRESS {pct}% | {p.Stage} | {p.Detail} | {p.SpeedKBps:F0} KB/s");
                    }
                });
                string activePort = targetPort;
                SerialLease? lease = SerialLease.Acquire(WriteLog);
                try
                {
                    if (installFw)
                    {
                        var updated = DeviceProtocol.InstallFirmware(activePort, pkg, progress, WriteLog, CancellationToken.None);
                        var latest = UsbDiscovery.ListDevices()
                            .FirstOrDefault(d => updated.Unit.StartsWith(d.Serial, StringComparison.OrdinalIgnoreCase));
                        if (latest is not null) activePort = latest.ComPort;
                    }
                    if (wipeFirst)
                    {
                        WriteLog("正在清空 TF 卡全部旧素材以进行全量冷重拷测速…");
                        DeviceProtocol.WipeAssets(activePort, pkg, WriteLog, CancellationToken.None);
                    }
                    var syncSw = System.Diagnostics.Stopwatch.StartNew();
                    var res = DeviceProtocol.SyncAssets(activePort, pkg, progress, WriteLog, CancellationToken.None);
                    syncSw.Stop();
                    double sec = syncSw.Elapsed.TotalSeconds;
                    double mbps = sec > 0.1 ? (pkg.TotalAssetBytes / 1048576.0) / sec : 0;
                    WriteLog($"CLI_DONE uploaded={res.Uploaded} skipped={res.Skipped} total={res.Total} elapsed_sec={sec:F1} avg_mbps={mbps:F2}");
                }
                finally
                {
                    lease?.Dispose();
                    if (lease?.ReleaseWarning is { Length: > 0 } warn)
                        WriteLog("WARN: " + warn);
                }
                Shutdown(0);
            }
            catch (Exception ex)
            {
                WriteLog("CLI_FAIL: " + ex);
                Shutdown(1);
            }
            return;
        }

        _singleInstance = new Mutex(true, @"Local\AIWorkspaceOfflineFlasher", out bool first);
        if (!first)
        {
            MessageBox.Show("AI 工作台离线烧录工具已在运行中，请切换至已打开的窗口。", "提示",
                MessageBoxButton.OK, MessageBoxImage.Information);
            Shutdown(0);
            return;
        }

        base.OnStartup(e);
        var window = new MainWindow();
        MainWindow = window;
        window.Show();
    }

    protected override void OnExit(ExitEventArgs e)
    {
        _singleInstance?.Dispose();
        base.OnExit(e);
    }
}
