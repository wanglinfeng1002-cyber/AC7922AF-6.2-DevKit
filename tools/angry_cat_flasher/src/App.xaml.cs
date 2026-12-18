using System.Diagnostics;
using System.IO;
using System.Security.Principal;
using System.Text;
using System.Windows;

namespace AngryCatFlasher;

public partial class App : Application
{
    private Mutex? _singleInstance;

    private static bool IsAdministrator()
    {
        if (!OperatingSystem.IsWindows()) return true;
        using var identity = WindowsIdentity.GetCurrent();
        return new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
    }

    protected override void OnStartup(StartupEventArgs e)
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

        if (e.Args.Length >= 1 && string.Equals(e.Args[0], "--self-test", StringComparison.OrdinalIgnoreCase))
        {
            string? reportPath = e.Args.Length >= 2 ? e.Args[1] : null;
            try
            {
                string summary = OfflinePackage.RunSelfTest(AppContext.BaseDirectory);
                if (e.Args.Length == 3) new MainWindow().CheckLayout(e.Args[2]);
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

        if (e.Args.Length >= 1 && string.Equals(e.Args[0], "--list", StringComparison.OrdinalIgnoreCase))
        {
            string? reportPath = e.Args.Length >= 2 ? e.Args[1] : null;
            try
            {
                using var pkg = OfflinePackage.Load(AppContext.BaseDirectory);
                using var engine = new AutoFlashEngine(pkg);
                var target = engine.Identify();
                string text = target is null
                    ? "disconnected"
                    : $"mode={target.Mode}\tbridge={target.Bridge.Serial}\tdevice={target.Device?.Serial ?? "-"}\tport={target.ComPort ?? "-"}\tbuild={pkg.ShortBuild}";
                if (!string.IsNullOrWhiteSpace(reportPath))
                    File.WriteAllText(reportPath, text + Environment.NewLine);
                Shutdown(target is null ? 2 : 0);
            }
            catch (Exception ex)
            {
                if (!string.IsNullOrWhiteSpace(reportPath))
                    File.WriteAllText(reportPath, "ERROR: " + ex.Message + Environment.NewLine);
                Shutdown(1);
            }
            return;
        }

        // Interactive GUI mode: raw WL83 SCSI disk access requires Windows Administrator
        if (!IsAdministrator())
        {
            try
            {
                Process.Start(new ProcessStartInfo(Environment.ProcessPath!)
                {
                    UseShellExecute = true,
                    Verb = "runas"
                });
            }
            catch (System.ComponentModel.Win32Exception cancelled) when (cancelled.NativeErrorCode == 1223) { }
            Shutdown();
            return;
        }

        string appKey = Path.GetFileNameWithoutExtension(Environment.ProcessPath ?? "CoverDeskFlasher");
        _singleInstance = new Mutex(true, $@"Local\CoverDeskOfflineFlasher_{appKey}", out bool first);
        if (!first)
        {
            MessageBox.Show("自动烧录工具已在运行中，请切换至已打开的窗口。", "提示",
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
