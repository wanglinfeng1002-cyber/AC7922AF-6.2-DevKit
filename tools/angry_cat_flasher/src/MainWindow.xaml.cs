using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Input;
using System.Windows.Threading;

namespace AngryCatFlasher;

public partial class MainWindow : Window
{
    private readonly DispatcherTimer _pollTimer = new() { Interval = TimeSpan.FromSeconds(3) };
    private readonly SemaphoreSlim _probeLock = new(1, 1);

    private OfflinePackage? _pkg;
    private AutoFlashEngine? _engine;
    private BoardTarget? _attached;
    private string? _lastDeviceBanner;
    private CancellationTokenSource? _cts;
    private bool _busy;
    private bool _canCancel;

    public MainWindow()
    {
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width - 26);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height - 26);
        Closing += (_, e) => e.Cancel = _busy;
        _pollTimer.Tick += async (_, _) => await DetectAsync(logChangesOnly: true);
        Loaded += async (_, _) =>
        {
            InitializePackage();
            await DetectAsync(logChangesOnly: false);
            _pollTimer.Start();
        };
        Closed += (_, _) =>
        {
            _pollTimer.Stop();
            _engine?.Dispose();
            _pkg?.Dispose();
        };
    }

    internal void CheckLayout(string file)
    {
        InitializePackage();
        try
        {
            if (_engine == null) throw new IOException(StatusText.Text);
            var size = new Size(896, 640);
            var root = (FrameworkElement)Content;
            Content = null;
            root.Measure(size);
            root.Arrange(new Rect(size));
            root.UpdateLayout();
            var bmp = new System.Windows.Media.Imaging.RenderTargetBitmap(896, 640, 96, 96,
                System.Windows.Media.PixelFormats.Pbgra32);
            bmp.Render(root);
            var png = new System.Windows.Media.Imaging.PngBitmapEncoder();
            png.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bmp));
            using var output = File.Create(file);
            png.Save(output);
        }
        finally { _engine?.Dispose(); _pkg?.Dispose(); }
    }

    private void DragTitle(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Left)
        {
            try { DragMove(); } catch { }
        }
    }

    private void CloseBtn_Click(object sender, RoutedEventArgs e)
    {
        if (_busy)
        {
            MessageBox.Show(this, "操作正在进行，请等待完成后再关闭。", "请稍候",
                MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        Close();
    }

    private void OpenWebsite(object sender, RoutedEventArgs e)
    {
        try
        {
            Process.Start(new ProcessStartInfo("https://frenix.cn/products/chipmoe-62/plays/")
            {
                UseShellExecute = true
            });
        }
        catch { }
    }

    private void OpenLogsDir_Click(object sender, RoutedEventArgs e)
    {
        if (_engine is null) return;
        try
        {
            Process.Start(new ProcessStartInfo(_engine.LogDirectory) { UseShellExecute = true });
        }
        catch { }
    }

    private void InitializePackage()
    {
        try
        {
            _pkg = OfflinePackage.Load(AppContext.BaseDirectory);
            _engine = new AutoFlashEngine(_pkg);

            string title = _pkg.EditionTitle;
            Title = $"Cover Desk · {title}自动烧录工具 v{_pkg.Manifest.Version}";
            CoverSubtitle.Text = $"{title}自动烧录工具";
            HeaderMeta.Text = $"v{_pkg.Manifest.Version}  ·  6.2 英寸  ·  AutoFlash";

            ReleaseText.Text = $"内置 {title} · 5 个角色 · 3 款键盘 · 8 种音效";
            HintText.Text = "无需 TF 卡。将覆盖原固件，写前自动备份，写后回读校验。";
            InstallAllBtn.Content = $"一键自动烧录{title}";
            FileBar.Visibility = Visibility.Collapsed;
            AppendLog($"已校验 {title} {_pkg.Manifest.Stamp}，镜像 {_pkg.ShortBuild}。键鼠同步请从官网玩法中心下载整合驱动包。");
        }
        catch (Exception ex)
        {
            ReleaseText.Text = "离线包校验失败";
            StatusText.Text = ex.Message;
            AppendLog("❌ " + ex.Message);
        }
        UpdateButtons();
    }

    private async Task DetectAsync(bool logChangesOnly)
    {
        if (_busy || _engine is null || !_probeLock.Wait(0)) return;
        try
        {
            BoardTarget? found = await Task.Run(() => _engine.Identify());
            if (_busy) return;
            _attached = found;

            string heading;
            string detail;
            if (found is null)
            {
                heading = "等待设备连接";
                detail = "请用 USB-C 数据线直连 1 台 Cover Desk 6.2 英寸设备。";
            }
            else
            {
                heading = found.Mode switch
                {
                    TargetMode.Runtime when !string.IsNullOrEmpty(found.ComPort) => $"设备已连接 · {found.ComPort}",
                    TargetMode.Runtime => "设备已连接 · 等待串口",
                    TargetMode.Download => "已进入 WL83 下载模式",
                    _ => "已识别 AutoFlash 恢复模式",
                };
                detail = found.Mode switch
                {
                    TargetMode.Runtime when found.Device is { } d => $"设备 {d.Serial}  ·  板载 {found.ShortBridge}…",
                    TargetMode.Download => $"下载口已就绪  ·  板载 {found.ShortBridge}…  ·  可直接点击烧录",
                    _ => $"板载 {found.ShortBridge}…  ·  支持空板/旧固件一键直刷",
                };
            }

            ConnectionText.Text = heading;
            StatusText.Text = detail;
            string banner = heading + "|" + detail;
            if (!logChangesOnly || banner != _lastDeviceBanner)
            {
                _lastDeviceBanner = banner;
                AppendLog(found is not null
                    ? $"已识别目标设备：{found.DisplayName}（mode={found.Mode}）"
                    : "等待设备连接：请用 USB-C 数据线直连 1 台 Cover Desk 6.2 英寸设备。");
            }
        }
        catch (Exception ex)
        {
            if (_busy) return;
            _attached = null;
            ConnectionText.Text = "等待设备确认";
            StatusText.Text = ex.Message;
            string banner = "ERR|" + ex.Message;
            if (!logChangesOnly || banner != _lastDeviceBanner)
            {
                _lastDeviceBanner = banner;
                AppendLog("⚠️ " + ex.Message);
            }
        }
        finally
        {
            _probeLock.Release();
            UpdateButtons();
        }
    }

    private void UpdateButtons()
    {
        bool ready = !_busy && _pkg is not null && _engine is not null;
        InstallAllBtn.IsEnabled = ready && _attached is not null;
        RefreshBtn.IsEnabled = !_busy;
        CancelBtn.Visibility = _busy && _canCancel ? Visibility.Visible : Visibility.Collapsed;
        CancelBtn.IsEnabled = _busy && _canCancel;

    }

    private void AppendLog(string message)
    {
        _engine?.WriteFileLog(message);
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
                    ? (eta.TotalMinutes >= 1 ? $"剩余 {(int)eta.TotalMinutes} 分 {eta.Seconds:D2} 秒" : $"剩余 {Math.Max(1, (int)eta.TotalSeconds)} 秒")
                    : "";
                StatsText.Text = $"{p.SpeedKBps:F0} KB/s  {etaStr}".Trim();
            }
            else
            {
                StatsText.Text = p.OverallFraction > 0 ? $"{Math.Clamp(p.OverallFraction * 100.0, 0, 100):F0}%" : "";
            }
        });
    }

    private async void RefreshBtn_Click(object sender, RoutedEventArgs e) => await DetectAsync(logChangesOnly: false);

    private void CopyLogBtn_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            Clipboard.SetText(LogBox.Text);
            DetailText.Text = "已复制运行日志到剪贴板。";
        }
        catch { }
    }

    private void CancelBtn_Click(object sender, RoutedEventArgs e)
    {
        if (!_canCancel) return;
        _cts?.Cancel();
        AppendLog("正在取消操作…");
    }

    private async void InstallAllBtn_Click(object sender, RoutedEventArgs e)
    {
        if (_busy || _pkg is null || _engine is null || _attached is not { } selected) return;
        _busy = true;
        _canCancel = true;
        _cts = new CancellationTokenSource();
        UpdateButtons();
        OverallBar.Value = 0;
        FileBar.Value = 0;
        StatsText.Text = "";
        IProgress<ProgressUpdate> progress = new Progress<ProgressUpdate>(ApplyProgress);

        await _probeLock.WaitAsync();
        try
        {
            SerialLease? previousHost = null;
            var outcome = await Task.Run(() =>
            {
                using var lease = previousHost = SerialLease.Acquire(AppendLog);
                using var pause = HostManager.Pause();
                return _engine.InstallFirmware(selected, progress, AppendLog,
                    allow => Dispatcher.Invoke(() => { _canCancel = allow; UpdateButtons(); }), _cts.Token);
            });
            string message = "黑猫工位固件和全部素材已写入，完整回读及键鼠握手通过。";
            if (previousHost?.ReleaseWarning is { } warning) message += "\n" + warning;
            if (!outcome.CaptureVerified) message += " 本次未能核验启动日志。";
            message += "\n键鼠同步请从官网玩法中心下载整合驱动包。";
            ApplyProgress(new ProgressUpdate("完成", "镜像和素材回读通过，详情请查看运行日志。", 1, 1, 0, null));
            AppendLog(message);
            MessageBox.Show(this, message, "完成", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (OperationCanceledException)
        {
            StageText.Text = "已取消";
            DetailText.Text = "尚未写入固件。";
        }
        catch (Exception ex)
        {
            StageText.Text = "操作未完成";
            DetailText.Text = ex.Message;
            LogExpander.IsExpanded = true;
            AppendLog("❌ " + ex.Message);
            _busy = false;
            _canCancel = false;
            UpdateButtons();
            MessageBox.Show(this, ex.Message, "未能完成", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        finally
        {
            _cts.Dispose();
            _cts = null;
            _busy = false;
            _canCancel = false;
            _probeLock.Release();
            _lastDeviceBanner = null;
            await DetectAsync(logChangesOnly: false);
        }
    }
}
