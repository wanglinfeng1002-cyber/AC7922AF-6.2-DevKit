using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Security.Principal;
using System.Windows;

namespace MacDisplayFlasher;

public partial class App : Application
{
    private Mutex? _singleInstance;

    protected override void OnStartup(StartupEventArgs e)
    {
        if (e.Args.Length >= 1 && string.Equals(e.Args[0], "--self-test", StringComparison.OrdinalIgnoreCase))
        {
            string? reportPath = e.Args.Length >= 2 ? e.Args[1] : null;
            try
            {
                string summary = OfflinePackage.RunSelfTest(AppContext.BaseDirectory);
                if (!string.IsNullOrWhiteSpace(reportPath))
                    File.WriteAllText(reportPath, summary);
                else
                    Console.WriteLine(summary);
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

        // Raw WL83 SCSI SPTD disk access requires an elevated interactive process.
        if (OperatingSystem.IsWindows())
        {
            using var identity = WindowsIdentity.GetCurrent();
            if (!new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator))
            {
                try
                {
                    Process.Start(new ProcessStartInfo(Environment.ProcessPath!)
                    {
                        UseShellExecute = true,
                        Verb = "runas",
                    });
                }
                catch (Win32Exception cancelled) when (cancelled.NativeErrorCode == 1223)
                {
                    // User declined UAC prompt.
                }
                Shutdown(0);
                return;
            }
        }

        _singleInstance = new Mutex(true, @"Local\MacDisplayOfflineFlasher", out bool first);
        if (!first)
        {
            MessageBox.Show("Mac 无线副屏离线烧录工具已在运行中，请切换至已打开的窗口。", "提示",
                MessageBoxButton.OK, MessageBoxImage.Information);
            Shutdown(0);
            return;
        }

        base.OnStartup(e);
        ShutdownMode = ShutdownMode.OnMainWindowClose;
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
