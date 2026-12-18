using System.Threading;
using System.Windows;

namespace AngryCatHost;

public partial class App : System.Windows.Application
{
    private Mutex? _instanceMutex;
    private EventWaitHandle? _wakeEvent;
    private CancellationTokenSource? _wakeCts;

    protected override void OnStartup(StartupEventArgs e)
    {
        bool createdNew;
        _instanceMutex = new Mutex(true, @"Local\AngryCatHost.SingleInstance", out createdNew);
        _wakeEvent = new EventWaitHandle(false, EventResetMode.AutoReset, @"Local\AngryCatHost.ShowPopup");

        if (!createdNew)
        {
            _wakeEvent.Set();
            Shutdown();
            return;
        }

        base.OnStartup(e);
        var window = new MainWindow();
        MainWindow = window;
        if (!e.Args.Contains("--sync", StringComparer.OrdinalIgnoreCase))
            window.Show();

        _wakeCts = new CancellationTokenSource();
        CancellationToken ct = _wakeCts.Token;
        _ = Task.Run(() =>
        {
            WaitHandle[] handles = [_wakeEvent, ct.WaitHandle];
            while (!ct.IsCancellationRequested)
            {
                if (WaitHandle.WaitAny(handles) == 0)
                    window.ShowPopup();
            }
        }, ct);
    }

    protected override void OnExit(ExitEventArgs e)
    {
        _wakeCts?.Cancel();
        _wakeEvent?.Dispose();
        _instanceMutex?.Dispose();
        base.OnExit(e);
    }
}
