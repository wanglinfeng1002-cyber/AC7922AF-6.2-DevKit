using System.Diagnostics;
using System.Windows;
using System.Windows.Media;

namespace MacDisplayFlasher;

public partial class MainWindow : Window
{
    private OfflinePackage? _pkg;
    private FlashRunner? _runner;
    private bool _busy;

    public MainWindow()
    {
        InitializeComponent();
        Loaded += (_, _) => Initialize();
        Closed += (_, _) =>
        {
            _runner?.Dispose();
            _pkg?.Dispose();
        };
    }

    private void Initialize()
    {
        try
        {
            _pkg = OfflinePackage.Load(AppContext.BaseDirectory);
            _runner = new FlashRunner(_pkg);
            var m = _pkg.Manifest;
            string afTag = _pkg.HasAutoFlashCli ? "含 AutoFlash CLI" : "JL_AUTO_BOOT / UBOOT 直连";
            PackageInfoText.Text =
                $"版本 v{m.Version} ({m.GitCommit}) · 固件 {m.FirmwareSize / 1024.0:F1} KiB ({_pkg.ShortFirmwareHash}) · {afTag}";
            AppendLog($"单文件离线包已校验：v{m.Version} ({m.GitCommit})，fw={m.FirmwareSize}B，loader={m.LoaderSize}B，备份目录={_runner.BackupDirectory}");
        }
        catch (Exception ex)
        {
            PackageInfoText.Text = "离线包校验失败：" + ex.Message;
            AppendLog("❌ " + ex.Message);
            FlashBtn.IsEnabled = false;
            OpenBackupBtn.IsEnabled = false;
        }
        RefreshDevices();
    }

    private void RefreshDevices()
    {
        if (_runner is null)
        {
            UpdateButtons(canFlash: false);
            return;
        }
        try
        {
            DetectedTarget target = _runner.Detect();
            DeviceStatusText.Text = target.Summary;
            bool canFlash = target.Mode == DetectedMode.DownloadReady ||
                            (target.Mode == DetectedMode.MacDisplayRuntime && !string.IsNullOrEmpty(target.RuntimeComPort)) ||
                            (target.Mode == DetectedMode.AutoFlashBridge && _pkg?.HasAutoFlashCli == true);
            DeviceStatusText.Foreground = canFlash
                ? new SolidColorBrush(Color.FromRgb(0x04, 0x78, 0x57))
                : new SolidColorBrush(Color.FromRgb(0xB4, 0x53, 0x09));
            AppendLog("设备检测：" + target.Summary);
            UpdateButtons(canFlash);
        }
        catch (Exception ex)
        {
            DeviceStatusText.Text = "安全拦截：" + ex.Message;
            DeviceStatusText.Foreground = new SolidColorBrush(Color.FromRgb(0xB9, 0x1C, 0x1C));
            AppendLog("⚠️ " + ex.Message);
            UpdateButtons(canFlash: false);
        }
    }

    private void UpdateButtons(bool canFlash)
    {
        FlashBtn.IsEnabled = !_busy && _runner is not null && canFlash;
        RefreshBtn.IsEnabled = !_busy;
        OpenBackupBtn.IsEnabled = _runner is not null;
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

    private void ApplyProgress(FlashProgress p)
    {
        Dispatcher.Invoke(() =>
        {
            StageText.Text = p.Stage;
            DetailText.Text = p.Detail;
            double clamped = Math.Clamp(p.Percent, 0, 100);
            OverallBar.Value = clamped;
            PercentText.Text = $"{clamped:F0}%";
        });
    }

    private void RefreshBtn_Click(object sender, RoutedEventArgs e) => RefreshDevices();

    private void CopyLogBtn_Click(object sender, RoutedEventArgs e)
    {
        try { Clipboard.SetText(LogBox.Text); } catch { }
    }

    private void OpenBackupBtn_Click(object sender, RoutedEventArgs e)
    {
        if (_runner is null) return;
        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe", _runner.BackupDirectory) { UseShellExecute = true });
        }
        catch { }
    }

    private async void FlashBtn_Click(object sender, RoutedEventArgs e)
    {
        if (_busy || _runner is null) return;
        _busy = true;
        UpdateButtons(canFlash: false);
        OverallBar.Value = 0;
        PercentText.Text = "0%";

        try
        {
            string backupFile = await Task.Run(() => _runner.ExecuteFlash(ApplyProgress, AppendLog));
            AppendLog($"✅ 烧录并逐字节校验成功（FLASH_VERIFY_OK）！16 MiB 备份：{backupFile}");
            MessageBox.Show(
                $"Mac 无线副屏固件已烧录并逐字节回读校验通过（FLASH_VERIFY_OK）！\n\n写前 16 MiB 完整备份已保存至：\n{backupFile}",
                "烧录成功",
                MessageBoxButton.OK,
                MessageBoxImage.Information);
        }
        catch (Exception ex)
        {
            StageText.Text = "烧录中止";
            DetailText.Text = ex.Message;
            AppendLog("❌ " + ex.Message);
            MessageBox.Show(ex.Message, "烧录未完成", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        finally
        {
            _busy = false;
            RefreshDevices();
        }
    }
}
