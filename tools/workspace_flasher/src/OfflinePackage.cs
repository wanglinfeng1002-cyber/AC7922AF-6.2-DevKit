using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace AIWorkspaceFlasher;

internal sealed record FxuHeader(
    [property: JsonPropertyName("format")] string Format,
    [property: JsonPropertyName("board")] string Board,
    [property: JsonPropertyName("build")] string Build,
    [property: JsonPropertyName("size")] int Size,
    [property: JsonPropertyName("sha256")] string Sha256);

internal sealed record TfAssetItem(
    [property: JsonPropertyName("path")] string Path,
    [property: JsonPropertyName("size")] int Size,
    [property: JsonPropertyName("sha256")] string Sha256);

internal sealed class ReadOnlySubStream : Stream
{
    private readonly Stream _base;
    private readonly long _offset;
    private readonly long _length;
    private long _position;

    public ReadOnlySubStream(Stream baseStream, long offset, long length)
    {
        _base = baseStream;
        _offset = offset;
        _length = length;
    }

    public override bool CanRead => true;
    public override bool CanSeek => true;
    public override bool CanWrite => false;
    public override long Length => _length;

    public override long Position
    {
        get => _position;
        set => Seek(value, SeekOrigin.Begin);
    }

    public override int Read(byte[] buffer, int offset, int count)
    {
        long remaining = _length - _position;
        if (remaining <= 0) return 0;
        if (count > remaining) count = (int)remaining;
        _base.Position = _offset + _position;
        int n = _base.Read(buffer, offset, count);
        _position += n;
        return n;
    }

    public override long Seek(long offset, SeekOrigin origin)
    {
        long next = origin switch
        {
            SeekOrigin.Begin => offset,
            SeekOrigin.Current => _position + offset,
            SeekOrigin.End => _length + offset,
            _ => throw new ArgumentOutOfRangeException(nameof(origin)),
        };
        if (next < 0 || next > _length) throw new IOException("流位置越界。");
        _position = next;
        return _position;
    }

    public override void Flush() { }
    public override void SetLength(long value) => throw new NotSupportedException();
    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
}

internal sealed class OfflinePackage : IDisposable
{
    public const string Board = "chipmoe-62-ac7922af-sd0b";
    public const int MaxAssetBytes = 16 * 1024 * 1024;
    public const long MaxTotalAssetBytes = 512L * 1024 * 1024;
    private static readonly byte[] TrailerMagic = Encoding.ASCII.GetBytes("FXWS1PK!");

    private readonly object _ioLock = new();
    private readonly FileStream? _exeStream;
    private readonly ZipArchive? _archive;
    private readonly string? _payloadRoot;

    public FxuHeader Header { get; }
    public int FxuHeaderBytes { get; }
    public string ShortBuild => Header.Build.Split('|')[2];
    public TfAssetItem[] Assets { get; }
    public long TotalAssetBytes { get; }
    public bool IsEmbeddedSingleFile => _archive is not null;

    private OfflinePackage(
        FileStream? exeStream,
        ZipArchive? archive,
        string? payloadRoot,
        FxuHeader header,
        int headerBytes,
        TfAssetItem[] assets)
    {
        _exeStream = exeStream;
        _archive = archive;
        _payloadRoot = payloadRoot;
        Header = header;
        FxuHeaderBytes = headerBytes;
        Assets = assets;
        TotalAssetBytes = assets.Sum(a => (long)a.Size);
    }

    public static bool ValidAssetPath(string path) =>
        path is "chipmoe/font.otf" or "chipmoe/OFL.txt" ||
        Regex.IsMatch(path, @"\Achipmoe/(?:gpt|gemini|deepseek|glm|kimi|minimax|hunyuan)/[a-z0-9_]{1,24}\.mjpg\z");

    private byte[] ReadEntryBytes(string relativePath)
    {
        if (_archive is not null)
        {
            lock (_ioLock)
            {
                var entry = _archive.GetEntry(relativePath)
                    ?? throw new FileNotFoundException("内置离线包缺少文件：" + relativePath);
                using var s = entry.Open();
                byte[] buf = new byte[entry.Length];
                s.ReadExactly(buf);
                return buf;
            }
        }
        return File.ReadAllBytes(Path.Combine(_payloadRoot!, relativePath.Replace('/', Path.DirectorySeparatorChar)));
    }

    public byte[] ReadVerifiedFirmwarePayload()
    {
        byte[] all = ReadEntryBytes("workspace.fxu");
        if (all.Length <= FxuHeaderBytes || all.Length - FxuHeaderBytes != Header.Size)
            throw new InvalidDataException("离线固件文件长度与头部不一致。");
        byte[] payload = all.AsSpan(FxuHeaderBytes).ToArray();
        string actual = Convert.ToHexString(SHA256.HashData(payload)).ToLowerInvariant();
        if (!string.Equals(actual, Header.Sha256, StringComparison.Ordinal))
            throw new InvalidDataException("离线固件 SHA-256 校验失败，请重新下载程序。");
        return payload;
    }

    public byte[] ReadVerifiedAssetBytes(TfAssetItem item)
    {
        byte[] data = ReadEntryBytes("tf/" + item.Sha256 + ".bin");
        if (data.Length != item.Size ||
            !Convert.ToHexString(SHA256.HashData(data)).Equals(item.Sha256, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"内置素材校验失败：{item.Path}，请重新下载程序。");
        return data;
    }

    public static OfflinePackage Load(string baseDir)
    {
        // 1. Prefer appended single-file payload inside the running EXE
        string? exePath = Environment.ProcessPath;
        if (!string.IsNullOrEmpty(exePath) && File.Exists(exePath))
        {
            var fs = new FileStream(exePath, FileMode.Open, FileAccess.Read, FileShare.Read);
            try
            {
                if (fs.Length > 24)
                {
                    byte[] trailer = new byte[24];
                    fs.Seek(-24, SeekOrigin.End);
                    fs.ReadExactly(trailer);
                    if (trailer.AsSpan(16, 8).SequenceEqual(TrailerMagic))
                    {
                        long offset = BinaryPrimitives.ReadInt64LittleEndian(trailer.AsSpan(0, 8));
                        long length = BinaryPrimitives.ReadInt64LittleEndian(trailer.AsSpan(8, 8));
                        if (offset > 0 && length > 64 && offset + length == fs.Length - 24)
                        {
                            var sub = new ReadOnlySubStream(fs, offset, length);
                            var archive = new ZipArchive(sub, ZipArchiveMode.Read, leaveOpen: false);
                            return LoadFromArchive(fs, archive);
                        }
                    }
                }
                fs.Dispose();
            }
            catch
            {
                fs.Dispose();
                throw;
            }
        }

        // 2. Fallback to external payload/ folder during development
        string payloadRoot = Path.Combine(baseDir, "payload");
        string fxuPath = Path.Combine(payloadRoot, "workspace.fxu");
        string manifestPath = Path.Combine(payloadRoot, "assets.json");
        if (!File.Exists(fxuPath) || !File.Exists(manifestPath))
            throw new FileNotFoundException("程序未内嵌离线固件包且当前目录缺少 payload\\，请重新下载完整单文件程序。");

        byte[] headBuf = new byte[1024];
        int headRead;
        long totalLen;
        using (var fs = File.OpenRead(fxuPath))
        {
            totalLen = fs.Length;
            headRead = fs.Read(headBuf, 0, headBuf.Length);
        }
        var (header, headerBytes) = ParseFxuHeader(headBuf, headRead, totalLen);
        var assets = ParseAndVerifyManifest(File.ReadAllText(manifestPath, Encoding.UTF8), rel =>
        {
            var fi = new FileInfo(Path.Combine(payloadRoot, rel.Replace('/', Path.DirectorySeparatorChar)));
            return fi.Exists ? fi.Length : -1;
        });
        return new OfflinePackage(null, null, payloadRoot, header, headerBytes, assets);
    }

    private static OfflinePackage LoadFromArchive(FileStream fs, ZipArchive archive)
    {
        var fxuEntry = archive.GetEntry("workspace.fxu")
            ?? throw new InvalidDataException("单文件程序内缺少 workspace.fxu。");
        byte[] headBuf = new byte[1024];
        int headRead;
        using (var s = fxuEntry.Open())
            headRead = s.Read(headBuf, 0, headBuf.Length);
        var (header, headerBytes) = ParseFxuHeader(headBuf, headRead, fxuEntry.Length);

        var manifestEntry = archive.GetEntry("assets.json")
            ?? throw new InvalidDataException("单文件程序内缺少 assets.json。");
        string manifestJson;
        using (var sr = new StreamReader(manifestEntry.Open(), Encoding.UTF8))
            manifestJson = sr.ReadToEnd();

        var assets = ParseAndVerifyManifest(manifestJson, rel =>
        {
            var e = archive.GetEntry(rel);
            return e is not null ? e.Length : -1;
        });
        return new OfflinePackage(fs, archive, null, header, headerBytes, assets);
    }

    private static (FxuHeader Header, int HeaderBytes) ParseFxuHeader(byte[] headBuf, int headRead, long totalLen)
    {
        int nl = Array.IndexOf(headBuf, (byte)'\n', 0, headRead);
        if (nl < 1) throw new InvalidDataException("workspace.fxu 缺少有效头部。");
        var header = JsonSerializer.Deserialize<FxuHeader>(Encoding.UTF8.GetString(headBuf, 0, nl))
            ?? throw new InvalidDataException("无法解析 workspace.fxu 头部。");
        if (header.Format != "FRENIX-USB-1" || header.Board != Board ||
            !Regex.IsMatch(header.Build ?? "", @"\AFRENIXUSB\|chipmoe-62-ac7922af-sd0b\|[0-9a-f]{20}\|\z") ||
            header.Size < 512 || header.Size > 12 * 1024 * 1024 ||
            !Regex.IsMatch(header.Sha256 ?? "", @"\A[0-9a-f]{64}\z") ||
            totalLen - (nl + 1) != header.Size)
            throw new InvalidDataException("workspace.fxu 头部元数据或型号校验失败。");
        return (header, nl + 1);
    }

    private static TfAssetItem[] ParseAndVerifyManifest(string json, Func<string, long> entryLength)
    {
        var assets = JsonSerializer.Deserialize<TfAssetItem[]>(json)
            ?? throw new InvalidDataException("无法解析 assets.json。");
        if (assets.Length == 0)
            throw new InvalidDataException("assets.json 素材清单为空。");

        var seen = new HashSet<string>(StringComparer.Ordinal);
        long sum = 0;
        foreach (var item in assets)
        {
            if (string.IsNullOrEmpty(item.Path) || !ValidAssetPath(item.Path) || !seen.Add(item.Path) ||
                item.Size <= 0 || item.Size > MaxAssetBytes ||
                !Regex.IsMatch(item.Sha256 ?? "", @"\A[0-9a-f]{64}\z"))
                throw new InvalidDataException("素材清单包含非法条目：" + item.Path);
            long actualLen = entryLength("tf/" + item.Sha256 + ".bin");
            if (actualLen != item.Size)
                throw new FileNotFoundException($"内置素材缺失或大小不符：{item.Path}");
            sum += item.Size;
        }
        if (sum > MaxTotalAssetBytes)
            throw new InvalidDataException("素材总大小超出安全上限。");
        return assets;
    }

    public static string RunSelfTest(string baseDir)
    {
        using var pkg = Load(baseDir);
        if (!pkg.IsEmbeddedSingleFile)
            throw new InvalidOperationException("当前不是单文件内嵌形态。");
        _ = pkg.ReadVerifiedFirmwarePayload();
        foreach (var item in pkg.Assets)
            _ = pkg.ReadVerifiedAssetBytes(item);
        DeviceProtocol.RunMockProtocolSelfTest(pkg);
        return $"SELF_TEST_OK single_file=1 build={pkg.ShortBuild} fxu_payload={pkg.Header.Size} assets={pkg.Assets.Length} total_bytes={pkg.TotalAssetBytes}";
    }

    public void Dispose()
    {
        _archive?.Dispose();
        _exeStream?.Dispose();
    }
}
