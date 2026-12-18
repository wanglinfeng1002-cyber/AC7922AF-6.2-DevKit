using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace MacDisplayFlasher;

internal sealed record OfflineManifest(
    [property: JsonPropertyName("format")] string Format,
    [property: JsonPropertyName("product")] string Product,
    [property: JsonPropertyName("version")] string Version,
    [property: JsonPropertyName("git_commit")] string GitCommit,
    [property: JsonPropertyName("firmware_file")] string FirmwareFile,
    [property: JsonPropertyName("firmware_size")] int FirmwareSize,
    [property: JsonPropertyName("firmware_sha256")] string FirmwareSha256,
    [property: JsonPropertyName("loader_file")] string LoaderFile,
    [property: JsonPropertyName("loader_size")] int LoaderSize,
    [property: JsonPropertyName("loader_sha256")] string LoaderSha256,
    [property: JsonPropertyName("autoflash_cli_file")] string? AutoFlashCliFile,
    [property: JsonPropertyName("autoflash_cli_size")] int AutoFlashCliSize,
    [property: JsonPropertyName("autoflash_cli_sha256")] string? AutoFlashCliSha256);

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
    public const string ExpectedFormat = "MACDISPLAY-OFFLINE-1";
    public const string ExpectedProduct = "AC7922AF-MacDisplay";
    public const int LoaderSize = 36032;
    public const string LoaderHash = "b2a48064fe659a63975a72ca5031f4b1811d1a8e7f650ea14c8d1b6a04e10461";
    private static readonly byte[] TrailerMagic = Encoding.ASCII.GetBytes("MDFL1PK!");

    private readonly object _ioLock = new();
    private readonly FileStream? _exeStream;
    private readonly ZipArchive? _archive;
    private readonly string? _payloadRoot;

    public OfflineManifest Manifest { get; }
    public bool IsEmbeddedSingleFile => _archive is not null;
    public bool HasAutoFlashCli => !string.IsNullOrWhiteSpace(Manifest.AutoFlashCliFile);
    public string ShortFirmwareHash => Manifest.FirmwareSha256[..12];

    private OfflinePackage(
        FileStream? exeStream,
        ZipArchive? archive,
        string? payloadRoot,
        OfflineManifest manifest)
    {
        _exeStream = exeStream;
        _archive = archive;
        _payloadRoot = payloadRoot;
        Manifest = manifest;
    }

    private static string Sha256Hex(byte[] data) =>
        Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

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

    public byte[] ReadVerifiedFirmware()
    {
        byte[] data = ReadEntryBytes(Manifest.FirmwareFile);
        if (data.Length != Manifest.FirmwareSize ||
            !string.Equals(Sha256Hex(data), Manifest.FirmwareSha256, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("内置固件镜像 SHA-256 校验失败，请重新下载程序。");
        if (!Wl83Flasher.ImageValid(data))
            throw new InvalidDataException("内置固件镜像头不是有效的 WL83 MacDisplay 镜像。");
        return data;
    }

    public byte[] ReadVerifiedLoader()
    {
        byte[] data = ReadEntryBytes(Manifest.LoaderFile);
        if (data.Length != LoaderSize ||
            !string.Equals(Sha256Hex(data), LoaderHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("内置 wl83loader.bin 校验失败，请重新下载程序。");
        return data;
    }

    public byte[]? ReadVerifiedAutoFlashCli()
    {
        if (string.IsNullOrWhiteSpace(Manifest.AutoFlashCliFile))
            return null;
        byte[] data = ReadEntryBytes(Manifest.AutoFlashCliFile);
        if (data.Length != Manifest.AutoFlashCliSize ||
            !string.Equals(Sha256Hex(data), Manifest.AutoFlashCliSha256, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("内置 autoflash_cli.exe 校验失败，请重新下载程序。");
        return data;
    }

    public static OfflinePackage Load(string baseDir)
    {
        // 1. Prefer appended single-file payload inside the running EXE.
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

        // 2. Fallback to external payload/ folder during local development.
        string payloadRoot = Path.Combine(baseDir, "payload");
        string manifestPath = Path.Combine(payloadRoot, "manifest.json");
        if (!File.Exists(manifestPath))
            throw new FileNotFoundException("程序未内嵌离线固件包且当前目录缺少 payload\\manifest.json，请重新下载完整单文件程序。");

        var manifest = ParseAndValidateManifest(File.ReadAllText(manifestPath, Encoding.UTF8), rel =>
        {
            var fi = new FileInfo(Path.Combine(payloadRoot, rel.Replace('/', Path.DirectorySeparatorChar)));
            return fi.Exists ? fi.Length : -1;
        });
        return new OfflinePackage(null, null, payloadRoot, manifest);
    }

    private static OfflinePackage LoadFromArchive(FileStream fs, ZipArchive archive)
    {
        var manifestEntry = archive.GetEntry("manifest.json")
            ?? throw new InvalidDataException("单文件程序内缺少 manifest.json。");
        string json;
        using (var sr = new StreamReader(manifestEntry.Open(), Encoding.UTF8))
            json = sr.ReadToEnd();

        var manifest = ParseAndValidateManifest(json, rel =>
        {
            var e = archive.GetEntry(rel);
            return e is not null ? e.Length : -1;
        });
        return new OfflinePackage(fs, archive, null, manifest);
    }

    private static OfflineManifest ParseAndValidateManifest(string json, Func<string, long> entryLength)
    {
        var manifest = JsonSerializer.Deserialize<OfflineManifest>(json)
            ?? throw new InvalidDataException("无法解析 manifest.json。");

        if (manifest.Format != ExpectedFormat || manifest.Product != ExpectedProduct)
            throw new InvalidDataException("离线包产品标识不匹配。");

        if (manifest.FirmwareFile != "firmware.bin" ||
            manifest.FirmwareSize <= 0 || manifest.FirmwareSize > 0xC00000 ||
            (manifest.FirmwareSize % 4096) != 0 ||
            !Regex.IsMatch(manifest.FirmwareSha256 ?? "", @"\A[0-9a-f]{64}\z") ||
            entryLength(manifest.FirmwareFile) != manifest.FirmwareSize)
            throw new InvalidDataException("离线包固件条目元数据校验失败。");

        if (manifest.LoaderFile != "wl83loader.bin" ||
            manifest.LoaderSize != LoaderSize ||
            !string.Equals(manifest.LoaderSha256, LoaderHash, StringComparison.OrdinalIgnoreCase) ||
            entryLength(manifest.LoaderFile) != LoaderSize)
            throw new InvalidDataException("离线包 WL83 Loader 元数据校验失败。");

        if (!string.IsNullOrWhiteSpace(manifest.AutoFlashCliFile))
        {
            if (manifest.AutoFlashCliFile != "autoflash_cli.exe" ||
                manifest.AutoFlashCliSize <= 0 ||
                !Regex.IsMatch(manifest.AutoFlashCliSha256 ?? "", @"\A[0-9a-f]{64}\z") ||
                entryLength(manifest.AutoFlashCliFile) != manifest.AutoFlashCliSize)
                throw new InvalidDataException("离线包 AutoFlash CLI 元数据校验失败。");
        }

        return manifest;
    }

    public static string RunSelfTest(string baseDir)
    {
        using var pkg = Load(baseDir);
        if (!pkg.IsEmbeddedSingleFile)
            throw new InvalidOperationException("当前不是单文件内嵌形态。");
        byte[] fw = pkg.ReadVerifiedFirmware();
        byte[] loader = pkg.ReadVerifiedLoader();
        byte[]? af = pkg.ReadVerifiedAutoFlashCli();
        Wl83Flasher.CheckTransportLayout();
        return $"SELF_TEST_OK single_file=1 version={pkg.Manifest.Version} commit={pkg.Manifest.GitCommit} fw={fw.Length} loader={loader.Length} autoflash={(af is not null ? 1 : 0)}";
    }

    public void Dispose()
    {
        _archive?.Dispose();
        _exeStream?.Dispose();
    }
}
