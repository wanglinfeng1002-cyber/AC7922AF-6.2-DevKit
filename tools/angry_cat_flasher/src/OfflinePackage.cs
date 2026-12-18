using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;
using System.Diagnostics;

namespace AngryCatFlasher;

internal sealed record ProgressUpdate(string Stage, string Detail, double OverallFraction,
    double FileFraction, double SpeedKBps, TimeSpan? Eta);
internal sealed record PackageManifest(string Version, string Stamp, string ImageSha256, int ImageSize,
    Dictionary<string, string> Files, Dictionary<string, string> Assets);

internal sealed class OfflinePackage : IDisposable
{
    public PackageManifest Manifest { get; }
    public string ShortBuild => Manifest.ImageSha256[..12];
    public string EditionTitle => "黑猫工位";
    private readonly ZipArchive _zip;

    private OfflinePackage(ZipArchive zip, PackageManifest manifest)
    {
        Manifest = manifest;
        _zip = zip;
    }

    public static OfflinePackage Load(string directory)
    {
        // 与原单文件工具相同的 ZIP 尾包，校验清单单独编进主程序集。
        using var meta = Assembly.GetExecutingAssembly().GetManifestResourceStream("manifest.json")!;
        using var buf = new MemoryStream();
        meta.CopyTo(buf);
        byte[] expected = buf.ToArray();
        var manifest = JsonSerializer.Deserialize<PackageManifest>(expected)!;
        using var stream = File.OpenRead(Environment.ProcessPath!);
        using var reader = new BinaryReader(stream);
        stream.Seek(-24, SeekOrigin.End);
        long start = reader.ReadInt64(), size = reader.ReadInt64();
        if (start <= 0 || size <= 0 || size > 256 * 1024 * 1024 || start != stream.Length - 24 - size ||
            !reader.ReadBytes(8).AsSpan().SequenceEqual("FXWS1PK!"u8))
            throw new InvalidDataException("离线包不完整，请重新复制。");
        stream.Position = start;
        var archive = new ZipArchive(new MemoryStream(reader.ReadBytes((int)size)), ZipArchiveMode.Read);
        try
        {
            var pkg = new OfflinePackage(archive, manifest);
            if (archive.Entries.Count != manifest.Files.Count + 1 ||
                !pkg.Read("manifest.json").AsSpan().SequenceEqual(expected))
                throw new InvalidDataException("离线包清单不匹配。");
            foreach (var name in manifest.Files.Keys) pkg.Read(name);
            if (manifest.Assets.Count != 2 || !manifest.Assets.ContainsKey("desk.bin") ||
                !manifest.Assets.ContainsKey("sound.bin"))
                throw new InvalidDataException("缺少画面或声音素材。");
            return pkg;
        }
        catch { archive.Dispose(); throw; }
    }

    private byte[] Read(string name)
    {
        var entry = _zip.GetEntry(name) ?? throw new IOException($"缺少 {name}");
        if (entry.Length <= 0 || entry.Length > 150 * 1024 * 1024)
            throw new InvalidDataException($"文件长度异常 {name}");
        using var source = entry.Open();
        var data = new byte[(int)entry.Length];
        source.ReadExactly(data);
        if (name != "manifest.json" && !Convert.ToHexString(SHA256.HashData(data))
            .Equals(Manifest.Files[name], StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"文件校验未通过 {name}");
        return data;
    }

    public byte[] ReadVerifiedImageBytes()
    {
        var image = Read("angry_cat.bin");
        if (!Wl83Flasher.ImageValid(image) || image.Length != Manifest.ImageSize ||
            Manifest.ImageSha256 != Manifest.Files["angry_cat.bin"]) throw new IOException("镜像信息不匹配。");
        return image;
    }
    public byte[] ReadVerifiedLoaderBytes()
    {
        if (Manifest.Files["wl83loader.bin"] != Wl83Flasher.LoaderHash) throw new IOException("下载器版本不符。");
        return Read("wl83loader.bin");
    }
    public void ExtractVerifiedBridge(string file) => File.WriteAllBytes(file, Read("autoflash_cli.exe"));
    public static string RunSelfTest(string directory)
    {
        using var pkg = Load(directory);
        _ = pkg.ReadVerifiedImageBytes();
        _ = pkg.ReadVerifiedLoaderBytes();
        var log = new BootLogCheck(pkg.Manifest.Stamp);
        log.Add("[AngryCat] " + pkg.Manifest.Stamp + " RGB565 1280x");
        log.Add("452\n[LCD] PB1\n[AngryCat] first frame submitted\n[AngryCat] frames=117");
        if (!log.Ready || !log.HasPower) throw new IOException("启动日志解析测试失败。");
        using var engine = new AutoFlashEngine(pkg);
        engine.VerifyBridgeExecutable();
        return $"SELF_TEST_OK single_file=1 autoflash=1 edition=angry_cat build={pkg.ShortBuild} host=external assets=2 embedded=1 tf=0";
    }
    public void Dispose() => _zip.Dispose();
}
