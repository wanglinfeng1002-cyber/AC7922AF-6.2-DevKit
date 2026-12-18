using System.ComponentModel;
using System.Drawing;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using Microsoft.Win32;
using Forms = System.Windows.Forms;

namespace AngryCatHost;

public partial class MainWindow : Window
{
    private const string RunKeyPath = @"Software\Microsoft\Windows\CurrentVersion\Run";
    private const string RunValueName = "AngryCatHost";

    private readonly CatLinkService _link = new();
    private readonly GlobalInputHook _hook = new();
    private readonly Forms.NotifyIcon _tray = new();
    private readonly System.Windows.Threading.DispatcherTimer _speedTimer = new()
        { Interval = TimeSpan.FromSeconds(1) };

    private Forms.ToolStripMenuItem? _trayToggleItem;
    private bool _syncWanted;
    private bool _serialWanted = true;
    private bool _reallyExiting;
    private long _sessionKeys;
    private long _sessionClicks;

    public MainWindow()
    {
        InitializeComponent();

        bool silentSync = Environment.GetCommandLineArgs().Contains("--sync", StringComparer.OrdinalIgnoreCase);
        _syncWanted = silentSync;

        MouseLeftButtonDown += (_, e) =>
        {
            if (e.LeftButton == MouseButtonState.Pressed) DragMove();
        };
        KeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape) DismissOrExit();
        };

        StartupCheck.IsChecked = IsStartupEnabled();
        SetupTray();

        _speedTimer.Tick += (_, _) => UpdateMetrics();
        _speedTimer.Start();

        _link.ConnectionChanged += (connected, msg) => Dispatcher.BeginInvoke(() =>
        {
            _hook.Clear();
            ApplySyncState();
            StatusText.Text = connected && !_hook.Registered ? "键鼠监听注册失败，请重启助手" : msg;
            StatusDot.Fill = new SolidColorBrush(connected
                ? System.Windows.Media.Color.FromRgb(0x22, 0xA6, 0x5A)
                : System.Windows.Media.Color.FromRgb(0xB4, 0xA4, 0x95));
            RefreshButtons();
            UpdateTrayTooltip(connected);
        });

        _hook.SignalReceived += OnInputSignal;

        // Ensure HWND exists BEFORE attaching Raw Input and starting USB scan (fixes SourceInitialized race & silent --sync boot)
        IntPtr hwnd = new WindowInteropHelper(this).EnsureHandle();
        if (!_hook.Attach(hwnd))
            StatusText.Text = "全局键鼠监听注册失败，请重启助手";

        RefreshButtons();
        _link.Connect(null);

        if (silentSync) ShowInTaskbar = false;
    }

    public void ShowPopup()
    {
        Dispatcher.Invoke(() =>
        {
            ShowInTaskbar = true;
            Show();
            WindowState = WindowState.Normal;
            Activate();
            Topmost = true;
            Topmost = false;
        });
    }

    private void SetupTray()
    {
        _tray.Icon = System.Drawing.Icon.ExtractAssociatedIcon(Environment.ProcessPath!) ?? SystemIcons.Application;
        Icon = Imaging.CreateBitmapSourceFromHIcon(_tray.Icon.Handle, Int32Rect.Empty,
            System.Windows.Media.Imaging.BitmapSizeOptions.FromEmptyOptions());
        _tray.Text = "黑猫工位 · USB 同步助手";
        _tray.Visible = true;
        _tray.DoubleClick += (_, _) => ShowPopup();

        var menu = new Forms.ContextMenuStrip();
        menu.Items.Add("打开状态弹窗", null, (_, _) => ShowPopup());
        _trayToggleItem = new Forms.ToolStripMenuItem("开启键鼠同步", null, (_, _) => Dispatcher.Invoke(ToggleSync));
        menu.Items.Add(_trayToggleItem);
        menu.Items.Add(new Forms.ToolStripSeparator());
        menu.Items.Add("退出助手", null, (_, _) => Dispatcher.Invoke(() =>
        {
            _reallyExiting = true;
            Close();
        }));
        _tray.ContextMenuStrip = menu;
    }

    private void UpdateTrayTooltip(bool connected)
    {
        string state = !connected ? "未连接" : (_syncWanted ? "同步中" : "已暂停");
        string port = _link.ConnectedPort != null ? $" ({_link.ConnectedPort})" : "";
        _tray.Text = $"黑猫工位 · {state}{port}";
    }

    private void ApplySyncState()
    {
        _hook.Enabled = _link.IsConnected && _hook.Registered && _syncWanted;
    }

    private void ToggleSync()
    {
        _syncWanted = !_syncWanted;
        if (_syncWanted && !_serialWanted)
        {
            _serialWanted = true;
            _link.Connect(null);
        }
        _hook.Clear();
        ApplySyncState();
        if (!_syncWanted && _link.IsConnected) _link.EnqueueCommand("CAT CLEAR");
        RefreshButtons();
        UpdateTrayTooltip(_link.IsConnected);
    }

    private void RefreshButtons()
    {
        if (_syncWanted)
        {
            PrimaryBtn.Content = "暂停键鼠同步";
            PrimaryBtn.Background = new SolidColorBrush(System.Windows.Media.Color.FromRgb(0x4E, 0x3D, 0x33));
            PrimaryBtn.BorderBrush = new SolidColorBrush(System.Windows.Media.Color.FromRgb(0x3E, 0x2F, 0x27));
        }
        else
        {
            PrimaryBtn.Content = "开启键鼠同步";
            PrimaryBtn.Background = new SolidColorBrush(System.Windows.Media.Color.FromRgb(0xD9, 0x5D, 0x24));
            PrimaryBtn.BorderBrush = new SolidColorBrush(System.Windows.Media.Color.FromRgb(0xC2, 0x4E, 0x1A));
        }

        if (_trayToggleItem != null)
            _trayToggleItem.Text = _syncWanted ? "暂停键鼠同步" : "开启键鼠同步";

        SecondaryBtn.Content = _serialWanted ? "释放串口" : "重新连接";
        HintText.Text = _syncWanted
            ? "同步运行中：点右上角 × 可收进系统托盘后台运行；角色与键盘在副屏直接点按切换。"
            : "当前未转发键鼠（输入密码安全）；点击“开启键鼠同步”立即联动副屏。";
    }

    private void UpdateMetrics()
    {
        MetricsText.Text = $"手速 {_hook.CurrentKpm()} KPM   ·   敲键 {_sessionKeys}   ·   点击 {_sessionClicks}";
    }

    private void OnInputSignal(InputSignal signal)
    {
        if (!_link.IsConnected || !_syncWanted) return;
        _link.EnqueueSignal(signal);
        if (signal.IsMouse)
        {
            if (signal.Code == 0) return;
            ++_sessionClicks;
            UpdateMetrics();
        }
        else if (signal.State != 0)
        {
            ++_sessionKeys;
            UpdateMetrics();
        }
    }

    private void PrimaryBtn_Click(object sender, RoutedEventArgs e) => ToggleSync();

    private void SecondaryBtn_Click(object sender, RoutedEventArgs e)
    {
        if (_serialWanted)
        {
            _serialWanted = false;
            _syncWanted = false;
            _hook.Clear();
            ApplySyncState();
            _link.Disconnect();
        }
        else
        {
            _serialWanted = true;
            _link.Connect(null);
        }
        RefreshButtons();
        UpdateTrayTooltip(_link.IsConnected);
    }

    private void DismissBtn_Click(object sender, RoutedEventArgs e) => DismissOrExit();

    private void DismissOrExit()
    {
        if (_syncWanted || _link.IsConnected)
        {
            Hide();
            ShowInTaskbar = false;
        }
        else
        {
            _reallyExiting = true;
            Close();
        }
    }

    private static bool IsStartupEnabled()
    {
        try
        {
            using RegistryKey? key = Registry.CurrentUser.OpenSubKey(RunKeyPath);
            return key?.GetValue(RunValueName) is string v && !string.IsNullOrWhiteSpace(v);
        }
        catch { return false; }
    }

    private void StartupCheck_Changed(object sender, RoutedEventArgs e)
    {
        try
        {
            using RegistryKey? key = Registry.CurrentUser.CreateSubKey(RunKeyPath);
            if (key == null) return;
            if (StartupCheck.IsChecked == true && !string.IsNullOrEmpty(Environment.ProcessPath))
                key.SetValue(RunValueName, $"\"{Environment.ProcessPath}\" --sync");
            else
                key.DeleteValue(RunValueName, false);
        }
        catch { }
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        if (!_reallyExiting && (_syncWanted || _link.IsConnected))
        {
            e.Cancel = true;
            Hide();
            ShowInTaskbar = false;
            return;
        }
        _speedTimer.Stop();
        _tray.Visible = false;
        _tray.Dispose();
        _hook.Dispose();
        _link.Dispose();
        base.OnClosing(e);
    }
}
