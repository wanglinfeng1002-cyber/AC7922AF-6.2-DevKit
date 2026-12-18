using System.IO;
using System.Text.RegularExpressions;

namespace AngryCatFlasher;

internal sealed class BootLogCheck(string stamp)
{
    private static readonly Regex Fault = new(
        @"(?im)^(?:\[[0-9:.]+\])?[ \t]*(?:-+[ \t]*exception error|CPU\d+ exception_analyze|\[0-CPU\][^\r\n]*emu err msg|(?:kernel )?panic\b|ASSERT\b[^\r\n]*\bfailed\b|stack ?overflow\b|watchdog (?:timeout|reset)\b)");
    private const string Backlight = "[LCD] PB1";
    private const string Heartbeat = "[AngryCat] frames=";
    private const string app = "[AngryCat] desk-";
    private const string ready = "[AngryCat] first frame submitted";
    private readonly string buildMarker = "[AngryCat] " + stamp + " RGB565 1280x452";
    private string tail = "";
    private int starts, builds, uiReady, backlights, heartbeats;

    public bool HasBuild => builds != 0;
    public bool HasPower => heartbeats > 0;
    public bool Ready => starts == 1 && builds == 1 && uiReady > 0 && backlights > 0;

    public void Add(string text)
    {
        if (text.Length == 0) return;
        string input = tail + text;
        if (Fault.IsMatch(input))
            throw new IOException("固件已写入，启动日志检测到固件异常。");
        starts += Added(app, input);
        builds += Added(buildMarker, input);
        uiReady += Added(ready, input);
        backlights += Added(Backlight, input);
        heartbeats += Added(Heartbeat, input);
        if (starts > 1 || builds > 1)
            throw new IOException("固件已写入，启动日志检测到设备重复启动。");
        tail = input.Length > 512 ? input[^512..] : input;
    }

    private int Added(string marker, string input)
    {
        int count = 0;
        int from = Math.Max(0, tail.Length - marker.Length + 1);
        for (int next = input.IndexOf(marker, from, StringComparison.Ordinal);
            next >= 0;
            next = input.IndexOf(marker, next + marker.Length, StringComparison.Ordinal))
            ++count;
        return count;
    }
}
