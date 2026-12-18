using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text;

namespace AngryCatFlasher;

// Host telemetry is scoped to a Windows logon session. Keep the guard alive
// across USB re-enumeration, including when the caller is a remote session.
internal sealed class SerialLease : IDisposable
{
    private static readonly string HostInstallRoot = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "CoverDesk", "Windows");

    private readonly string directory;
    private readonly Process guard;
    private readonly Action<string> log;
    private bool closed;
    private bool acquired;
    public string? ReleaseWarning { get; private set; }

    private static Version? InstalledHostVersion()
    {
        try
        {
            string pointer = Path.Combine(HostInstallRoot, "current");
            if (!File.Exists(pointer) || !Version.TryParse(File.ReadAllText(pointer).Trim(), out Version? version))
                return null;
            string exe = Path.Combine(HostInstallRoot, version.ToString(), "CoverDesk.exe");
            if (!File.Exists(exe)) return null;
            return AssemblyName.GetAssemblyName(exe).Version == version ? version : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or BadImageFormatException)
        {
            return null;
        }
    }

    private SerialLease(Action<string> log)
    {
        this.log = log;
        directory = Directory.CreateTempSubdirectory("AIWorkspace-port-").FullName;
        using var input = Assembly.GetExecutingAssembly().GetManifestResourceStream("SerialLease.ps1")
            ?? throw new IOException("缺少串口协调组件。");
        using var reader = new StreamReader(input, Encoding.UTF8);
        var start = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"))
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            WindowStyle = ProcessWindowStyle.Hidden,
            WorkingDirectory = directory
        };
        foreach (string arg in new[]
        {
            "-NoProfile", "-NonInteractive", "-EncodedCommand",
            Convert.ToBase64String(Encoding.Unicode.GetBytes(reader.ReadToEnd()))
        })
            start.ArgumentList.Add(arg);
        start.Environment.Remove("PSModulePath");
        start.Environment["CD_LEASE_PID"] = Environment.ProcessId.ToString();
        guard = Process.Start(start) ?? throw new IOException("无法启动串口协调。");
    }

    public static SerialLease? Acquire(Action<string> log)
    {
        if (InstalledHostVersion() is null) return null;
        var lease = new SerialLease(log);
        try
        {
            var timer = Stopwatch.StartNew();
            while (timer.Elapsed < TimeSpan.FromSeconds(30) && !lease.guard.HasExited)
            {
                if (lease.Read("ready") is { Length: > 0 } status)
                {
                    lease.acquired = true;
                    log("SERIAL_HELD " + status);
                    return lease;
                }
                Thread.Sleep(100);
            }
            throw new IOException(lease.Read("error") ?? "无法确认上位机已释放串口，已停止。");
        }
        catch
        {
            lease.Dispose();
            throw;
        }
    }

    private string? Read(string name)
    {
        try { return File.ReadAllText(Path.Combine(directory, name)); }
        catch (IOException) { return null; }
    }

    public void Dispose()
    {
        if (closed) return;
        closed = true;
        try
        {
            try { File.WriteAllText(Path.Combine(directory, "release"), "1"); }
            catch (IOException) { }
            int waitMs = acquired ? 25000 : 3000;
            if (!guard.WaitForExit(waitMs))
            {
                log("SERIAL_RESTORE_PENDING 请检查上位机后台同步。");
                try { guard.Kill(entireProcessTree: true); guard.WaitForExit(3000); }
                catch { }
                return;
            }
            var done = Read("done");
            var error = Read("error");
            log(error != null ? "SERIAL_ERROR " + error : "SERIAL_RELEASED " + done);
            if (error != null && Read("ready") != null)
                ReleaseWarning = "后台同步恢复失败，请重新打开 Cover Desk。" + error;
        }
        finally
        {
            try { Directory.Delete(directory, true); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            guard.Dispose();
        }
    }
}
