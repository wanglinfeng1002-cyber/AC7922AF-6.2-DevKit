using System.IO;
using System.Threading.Channels;

namespace AngryCatHost;

internal sealed class CatLinkService : IDisposable
{
    private readonly Channel<string> _tx = Channel.CreateBounded<string>(new BoundedChannelOptions(48)
    {
        SingleReader = true,
        SingleWriter = false,
        FullMode = BoundedChannelFullMode.Wait,
    });

    private readonly CancellationTokenSource _cts = new();
    private readonly Task _worker;
    private Win32Serial? _serial;
    private readonly object _connLock = new();
    private string? _preferredPort;
    private volatile bool _wantConnected;
    private int _version;
    private volatile bool _overflow;
    private long _lastTxMs;

    public bool IsConnected
    {
        get { lock (_connLock) return _serial != null; }
    }

    public string? ConnectedPort
    {
        get { lock (_connLock) return _serial?.PortName; }
    }

    public event Action<int,int>? SelectionChanged;
    public static string TimeCommand()
    {
        var t=DateTime.Now;
        return FormattableString.Invariant($"CAT TIME {t.Year} {t.Month} {t.Day} {(int)t.DayOfWeek} {t.Hour} {t.Minute} {t.Second}");
    }

    public event Action<bool, string>? ConnectionChanged;

    public CatLinkService()
    {
        _worker = Task.Run(WorkerLoop);
    }

    public void Connect(string? portName)
    {
        _preferredPort = string.IsNullOrWhiteSpace(portName) ? null : portName;
        _wantConnected = true;
        Interlocked.Increment(ref _version);
        CloseSerial("正在切换连接...");
    }

    public void Disconnect()
    {
        _wantConnected = false;
        Interlocked.Increment(ref _version);
        CloseSerial("已手动断开");
    }

    public void EnqueueSignal(InputSignal signal)
    {
        if (!IsConnected) return;
        string cmd = signal.IsMouse
            ? $"CAT M {signal.X} {signal.Y} {signal.State}"
            : $"CAT K {signal.Code} {signal.State}";
        EnqueueCommand(cmd);
    }

    public void EnqueueCommand(string command)
    {
        if (!IsConnected) return;
        if (!_tx.Writer.TryWrite(command)) _overflow = true;
    }

    private void CloseSerial(string reason)
    {
        Win32Serial? old;
        lock (_connLock)
        {
            old = _serial;
            _serial = null;
        }
        if (old != null)
        {
            try { old.Query("CAT CLEAR", "CAT OK", 180); } catch { }
            old.Dispose();
            ConnectionChanged?.Invoke(false, reason);
        }
    }

    private Win32Serial? TryConnectAny()
    {
        List<SerialPortChoice> ports = Win32Serial.ListPorts();
        IEnumerable<SerialPortChoice> candidates = _preferredPort != null
            ? ports.Where(p => string.Equals(p.PortName, _preferredPort, StringComparison.OrdinalIgnoreCase))
            : ports.Where(p => p.IsCoverDesk);

        foreach (SerialPortChoice candidate in candidates)
        {
            Win32Serial? serial = null;
            try
            {
                serial = new Win32Serial(candidate.PortName);
                string? reply = serial.Query("CAT?", "CAT ", 650) ?? serial.Query("CAT?", "CAT ", 650);
                if (reply == "CAT 4")
                {
                    if (serial.Query("CAT CLEAR","CAT OK") != "CAT OK" ||
                        serial.Query(TimeCommand(),"CAT OK") != "CAT OK")
                        throw new IOException("副屏初始化失败");
                    return serial;
                }
                serial.Dispose();
            }
            catch
            {
                try { serial?.Dispose(); } catch { }
            }
        }
        return null;
    }

    private async Task WorkerLoop()
    {
        CancellationToken ct = _cts.Token;
        long nextTime=0;
        while (!ct.IsCancellationRequested)
        {
            try
            {
                if (!_wantConnected)
                {
                    await Task.Delay(150, ct);
                    continue;
                }

                Win32Serial? active;
                lock (_connLock) active = _serial;

                if (active == null)
                {
                    int attempt = Volatile.Read(ref _version);
                    Win32Serial? opened = TryConnectAny();
                    if (opened != null)
                    {
                        lock (_connLock)
                        {
                            if (attempt != _version || !_wantConnected || ct.IsCancellationRequested)
                            {
                                opened.Dispose();
                                continue;
                            }
                            while (_tx.Reader.TryRead(out _)) { }
                            _overflow = false;
                            _serial = opened;
                        }
                        nextTime = Environment.TickCount64 + 30000;
                        _lastTxMs = Environment.TickCount64;
                        ConnectionChanged?.Invoke(true, $"已连接 {opened.PortName} (五角色工位就绪)");
                    }
                    else
                    {
                        string target = _preferredPort ?? "黑猫工位";
                        ConnectionChanged?.Invoke(false, $"等待 {target} 接入（需 五角色 CAT 4 固件）...");
                        await Task.Delay(1200, ct);
                    }
                    continue;
                }

                using var waitCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
                waitCts.CancelAfter(400);
                try { await _tx.Reader.WaitToReadAsync(waitCts.Token); }
                catch (OperationCanceledException) when (!ct.IsCancellationRequested) { }
                if (_overflow)
                {
                    _overflow = false;
                    while (_tx.Reader.TryRead(out _)) { }
                    if (active.Query("CAT CLEAR","CAT OK")!="CAT OK") throw new IOException("释放按键失败");
                }
                for (int i=0;i<24 && _tx.Reader.TryRead(out string? cmd);i++)
                {
                    if (cmd.StartsWith("CAT K ") || cmd.StartsWith("CAT M ")) active.WriteLine(cmd);
                    else if (active.Query(cmd, "CAT OK")?.StartsWith("CAT OK")!=true)
                        throw new IOException("副屏命令超时");
                }
                long now=Environment.TickCount64;
                if (now>=nextTime)
                {
                    if(active.Query(TimeCommand(),"CAT OK")!="CAT OK")throw new IOException("校时失败");
                    nextTime=now+30000;
                }
                if (now-_lastTxMs>=900)
                {
                    string? pong=active.Query("CAT PING","CAT OK");
                    if (pong==null || !pong.StartsWith("CAT OK "))throw new IOException("设备心跳超时");
                    var parts = pong.Split(' ',StringSplitOptions.RemoveEmptyEntries);
                    if (parts.Length != 13 || parts[2]!="87" ||
                        !int.TryParse(parts[11],out int theme) || theme is <0 or >2 ||
                        !int.TryParse(parts[12],out int role) || role is <0 or >4)
                        throw new IOException("副屏主题状态无效");
                    SelectionChanged?.Invoke(theme,role);
                    _lastTxMs=now;
                }
            }
            catch (OperationCanceledException)
            {
                break;
            }
            catch (Exception ex)
            {
                CloseSerial($"连接中断：{ex.Message}，正在重连...");
                try { await Task.Delay(1000, ct); } catch { break; }
            }
        }
    }

    public void Dispose()
    {
        _wantConnected=false;
        _cts.Cancel();
        CloseSerial("已退出");
        try { _worker.Wait(800); } catch { }
        _cts.Dispose();
    }
}
