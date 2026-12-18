using System.Diagnostics;
using System.Windows;

namespace AIWorkspaceFlasher;

public partial class MainWindow : Window
{
    private OfflinePackage? _pkg;
    private CancellationTokenSource? _cts;
    private bool _busy;

    public MainWindow()
    {
        InitializeComponent();
        Loaded += (_, _) => Initialize();
        Closed += (_, _) => _pkg?.Dispose();
    }

    private void Initialize()
    {
        try
        {
            _pkg = OfflinePackage.Load(AppContext.BaseDirectory);
            PackageInfoText.Text =
                $"目标固件：AI 工作台 ({_pkg.ShortBuild}) · 固件 {_pkg.Header.Size / 1048576.0:F2} MiB · 配套素材 {_pkg.Assets.Length} 个 ({_pkg.TotalAssetBytes / 1048576.0:F1} MiB，含 7 套角色动画与字体)";
            AppendLog($"已加载离线包：build={_pkg.ShortBuild}，素材={_pkg.Assets.Length} 个（{_pkg.TotalAssetBytes / 1048576.0:F1} MiB）。");
        }
        catch (Exception ex)
        {
            PackageInfoText.Text = "离线包校验失败：" + ex.Message;
            AppendLog("❌ " + ex.Message);
            InstallAllBtn.IsEnabled = false;
            SyncOnlyBtn.IsEnabled = false;
        }
        RefreshDevices();
    }

    private void RefreshDevices()
    {
        var devices = UsbDiscovery.ListDevices();
        DeviceCombo.ItemsSource = devices;
        if (devices.Count > 0)
        {
            DeviceCombo.SelectedIndex = 0;
            AppendLog($"检测到 {devices.Count} 台 Cover Desk 设备：{string.Join("，", devices.Select(d => d.DisplayName))}");
        }
        else
        {
            AppendLog("未检测到已连接的 Cover Desk 设备（VID_303A:PID_4001）。请插紧 USB-C 数据线后点击「刷新设备」。");
        }
        if (Process.GetProcessesByName("CoverDesk").Length > 0)
        {
            AppendLog("⚠️ 检测到 CoverDesk 桌面助手正在后台运行，可能占用设备串口；开始前建议先退出托盘中的 CoverDesk。");
        }
        UpdateButtons();
    }

    private void UpdateButtons()
    {
        bool ready = !_busy && _pkg is not null && DeviceCombo.SelectedItem is DiscoveredDevice;
        InstallAllBtn.IsEnabled = ready;
        SyncOnlyBtn.IsEnabled = ready;
        RefreshBtn.IsEnabled = !_busy;
        DeviceCombo.IsEnabled = !_busy;
        CancelBtn.IsEnabled = _busy;
    }

    private void AppendLog(string message)
    {
        string line = $"[{DateTime.Now:HH:mm:ss}] {message}\n";
        Dispatcher.Invoke(() =>
        {
            LogBox.AppendText(line);
            LogBox.ScrollToEnd();
        });
    }

    private void ApplyProgress(ProgressUpdate p)
    {
        Dispatcher.Invoke(() =>
        {
            StageText.Text = p.Stage;
            DetailText.Text = p.Detail;
            OverallBar.Value = Math.Clamp(p.OverallFraction * 100.0, 0, 100);
            FileBar.Value = Math.Clamp(p.FileFraction * 100.0, 0, 100);
            if (p.SpeedKBps > 1)
            {
                string etaStr = p.Eta is { } eta
                    ? (eta.TotalMinutes >= 1 ? $"预计剩余 {(int)eta.TotalMinutes} 分 {eta.Seconds:D2} 秒" : $"预计剩余 {Math.Max(1, (int)eta.TotalSeconds)} 秒")
                    : "";
                StatsText.Text = $"{p.SpeedKBps:F0} KB/s  {etaStr}".Trim();
            }
            else
            {
                StatsText.Text = "";
            }
        });
    }

    private void RefreshBtn_Click(object sender, RoutedEventArgs e) => RefreshDevices();

    private void CopyLogBtn_Click(object sender, RoutedEventArgs e)
    {
        try { Clipboard.SetText(LogBox.Text); } catch { }
    }

    private void CancelBtn_Click(object sender, RoutedEventArgs e)
    {
        _cts?.Cancel();
        AppendLog("正在停止传输（当前进度已保留断点，下次可继续）…");
    }

    private async void InstallAllBtn_Click(object sender, RoutedEventArgs e) => await RunWorkflowAsync(installFirmware: true);

    private async void SyncOnlyBtn_Click(object sender, RoutedEventArgs e) => await RunWorkflowAsync(installFirmware: false);

    private async Task RunWorkflowAsync(bool installFirmware)
    {
        if (_busy || _pkg is null || DeviceCombo.SelectedItem is not DiscoveredDevice selected) return;

        var conflicting = Process.GetProcessesByName("CoverDesk");
        if (conflicting.Length > 0)
        {
            var answer = MessageBox.Show(
                "检测到 CoverDesk 桌面助手正在后台运行，它会自动占用设备串口（尤其是固件重启后），导致烧录或素材同步失败。\n\n是否先关闭 CoverDesk 桌面助手并继续？",
                "检测到串口占用风险",
                MessageBoxButton.YesNo,
                MessageBoxImage.Question);
            if (answer != MessageBoxResult.Yes)
            {
                AppendLog("已取消：请先手动退出 CoverDesk 桌面助手后再重试。");
                foreach (var p in conflicting) p.Dispose();
                return;
            }
            foreach (var p in conflicting)
            {
                try
                {
                    if (!p.HasExited)
                    {
                        p.CloseMainWindow();
                        if (!p.WaitForExit(1500)) p.Kill();
                    }
                }
                catch { }
                finally { p.Dispose(); }
            }
            AppendLog("已关闭后台 CoverDesk 桌面助手以释放设备串口。");
            await Task.Delay(800);
        }

        _busy = true;
        _cts = new CancellationTokenSource();
        UpdateButtons();
        OverallBar.Value = 0;
        FileBar.Value = 0;
        var progress = new Progress<ProgressUpdate>(ApplyProgress);

        try
        {
            string activePort = selected.ComPort;
            await Task.Run(() =>
            {
                if (installFirmware)
                {
                    AppendLog($"开始在 {activePort} 上执行离线固件升级（目标 {_pkg.ShortBuild}）…");
                    var updated = DeviceProtocol.InstallFirmware(activePort, _pkg, progress, AppendLog, _cts.Token);
                    // Re-locate COM port after reboot in case Windows assigned a different port number
                    var latest = UsbDiscovery.ListDevices()
                        .FirstOrDefault(d => updated.Unit.StartsWith(d.Serial, StringComparison.OrdinalIgnoreCase));
                    if (latest is not null) activePort = latest.ComPort;
                }

                AppendLog($"开始在 {activePort} 上校验并同步全部 {_pkg.Assets.Length} 个离线 TF 卡素材…");
                var res = DeviceProtocol.SyncAssets(activePort, _pkg, progress, AppendLog, _cts.Token);
                AppendLog($"✅ 全部完成！本次新写入 {res.Uploaded} 个，跳过已有 {res.Skipped} 个，合计 {res.Total}/{res.Total} 校验一致。");
            }, _cts.Token);

            MessageBox.Show("AI 工作台固件与全部 145 个 TF 卡素材已完成离线安装与校验！", "完成",
                MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (OperationCanceledException)
        {
            StageText.Text = "已暂停（保留断点）";
            DetailText.Text = "可随时重新点击按钮从断点继续同步。";
            AppendLog("已由用户取消，下次运行将自动从断点续传。");
        }
        catch (Exception ex)
        {
            StageText.Text = "操作未完成";
            DetailText.Text = ex.Message;
            AppendLog("❌ " + ex.Message);
            MessageBox.Show(ex.Message, "未能完成", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        finally
        {
            _cts.Dispose();
            _cts = null;
            _busy = false;
            RefreshDevices();
        }
    }
}
