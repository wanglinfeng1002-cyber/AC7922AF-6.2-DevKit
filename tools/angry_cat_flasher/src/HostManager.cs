using System.Diagnostics;
using System.IO;
using System.Text.RegularExpressions;

namespace AngryCatFlasher;

// 与已发布的后台助手共用维护事件，烧录完成后让原实例自行重连。
internal static class HostManager
{
    private const string Prefix = @"Local\AngryCatHost.";

    private static bool Running()
    {
        if (!Mutex.TryOpenExisting(Prefix + "SingleInstance", out var m)) return false;
        m.Dispose();
        return true;
    }

    private static bool IsSet(string name)
    {
        if (!EventWaitHandle.TryOpenExisting(Prefix + name, out var e)) return false;
        using (e) return e.WaitOne(0);
    }

    internal static IDisposable Pause()
    {
        var signal = new EventWaitHandle(true, EventResetMode.ManualReset, Prefix + "Maintenance", out bool own);
        if (own && SpinWait.SpinUntil(() => !Running() || IsSet("Released"), 8000)) return signal;
        signal.Dispose();
        throw new IOException("串口正在使用，请稍后重试。");
    }
}
