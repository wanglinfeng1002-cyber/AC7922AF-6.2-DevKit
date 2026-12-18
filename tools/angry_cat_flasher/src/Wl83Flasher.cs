// Based on the WL83 Windows transport shared with AC7922AF-AIGallery.
// Cover Desk uses its own identifiers, 12 MiB image window and AutoFlash reset.
#nullable disable
using System.Security.Cryptography;
namespace AngryCatFlasher;
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Microsoft.Win32.SafeHandles;

internal sealed class FlashWriteException : IOException
{
    internal FlashWriteException(int offset, Exception cause)
        : base(String.Format("Flash 扇区写入失败：0x{0:X8}", offset), cause) { }
}

internal static partial class Wl83Flasher
{
    private const int Sector = 4096, Page = 512, Capacity = 0x1000000, MaxImage = 0xc00000;
    private const int LoaderStart = 0x00103000, LoaderHeader = 0xc0;
    internal const string LoaderHash = "b2a48064fe659a63975a72ca5031f4b1811d1a8e7f650ea14c8d1b6a04e10461";
    private static readonly byte[] Floating = { 2, 128, 160, 162, 40, 0 };

    private static string Hash(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    internal static void Flash(string device, byte[] loader, byte[] image, string backupFile,
        Action validate, Action<string,int> report)
    {
        if (loader.Length != 36032 || Hash(loader) != LoaderHash || !ImageValid(image))
            throw new IOException("WL83 Loader、镜像头或写入范围无效。");
        validate();
        string path = BootDisk.Resolve(device);
        using var scsi = new Scsi(path);
        void Bound()
        {
            validate();
            if (!StringComparer.OrdinalIgnoreCase.Equals(path, BootDisk.Resolve(device)))
                throw new IOException("下载设备已变化，停止操作。");
        }
        bool backupVerified = false;
        try
        {
            Execute(scsi, loader, image, backupFile, report, Bound, Thread.Sleep,
                onBackupVerified: () => backupVerified = true);
        }
        catch (Exception cause) when ((cause is Win32Exception || cause is IOException) &&
                                      !backupVerified)
        {
            throw new IOException("写前备份未通过，本次未擦写。" + cause.Message, cause);
        }
    }

    internal interface IScsiTransport
    {
        byte[] Transfer(byte[] cdb, byte[] outgoing, int incoming);
    }

    private static void Execute(IScsiTransport scsi, byte[] loader, byte[] image, string backupFile,
        Action<string, int> report, Action binding, Action<int> delay, bool runAppAfterVerify = false, Action onBackupVerified = null)
    {
            binding();
            var inquiry = InquiryWithRetry(scsi, binding, delay, report);
            if (Encoding.ASCII.GetString(inquiry, 8, 8).Trim() != "WL83" ||
                Encoding.ASCII.GetString(inquiry, 16, 16).Trim() != "UBOOT1.00")
                throw new IOException("磁盘 SCSI INQUIRY 不属于 WL83 UBOOT1.00。");
            report("校验并上传 WL83 Loader 到 RAM", 0);
            for (int offset = LoaderHeader; offset < loader.Length; offset += Page)
            {
                var part = new byte[Math.Min(Page, loader.Length - offset)];
                Buffer.BlockCopy(loader, offset, part, 0, part.Length);
                CommandWithRetry(scsi, 0xfb06, Address(LoaderStart + offset - LoaderHeader, part.Length, part), part, 0, false, binding, delay, report, "上传 Loader");
            }
            for (int offset = LoaderHeader; offset < loader.Length; offset += Page)
            {
                int size = Math.Min(Page, loader.Length - offset);
                var actual = CommandWithRetry(scsi, 0xfd07, Address(LoaderStart + offset - LoaderHeader, size, null), null, size, false, binding, delay, report, "回读 Loader");
                if (!Equal(actual, 0, loader, offset, size)) throw new IOException("WL83 Loader RAM 回读不一致。");
            }
            binding();
            report("RAM 回读通过，正在启动 WL83 加载器", 0);
            Command(scsi, 0xfb08, Address(LoaderStart, 0x11, null), null, 16, true);
            // RAM verification has completed. Let the loader claim the SPI bus.
            delay(500);
            binding();
            var info = CommandWithRetry(scsi, 0xfc0a, null, null, 16, true, binding, delay, report, "查询 Flash 信息");
            var id = CommandWithRetry(scsi, 0xfc0b, null, null, 16, true, binding, delay, report, "查询 Flash ID");
            var buffer = CommandWithRetry(scsi, 0xfc14, null, null, 16, true, binding, delay, report, "查询传输缓冲");
            int usbSize = (buffer[2] << 24) | (buffer[3] << 16) | (buffer[4] << 8) | buffer[5];
            if ((info[2] != 3 && info[2] != 0x16) || info[4] != 0x18 || info[6] == 0 || info[6] == 0xff ||
                (id[2] == 0 && id[3] == 0 && id[4] == 0) || (id[2] == 0xff && id[3] == 0xff && id[4] == 0xff) ||
                usbSize < Sector || usbSize > UInt16.MaxValue)
                throw new IOException("WL83 Loader 未确认 16 MiB SPI NOR 或传输缓冲异常。");
            // This is the vendor Loader's normal read initialization, also used by the macOS tool.
            CommandWithRetry(scsi, 0xfc09, Address(0x00ac6900, -1, null), null, 16, true, binding, delay, report, "初始化 Flash 读取");
            Func<int, byte[]> readSector = offset => ReadSector(scsi, offset, binding, delay, report);
            byte[] stable = null;
            for (int i = 0; i < 5; ++i)
            {
                var first = readSector(0);
                delay(150);
                var second = readSector(0);
                if (Equal(first, 0, second, 0, Sector) && !IsFloating(first)) { stable = first; break; }
                delay(200);
            }
            if (stable == null) throw new IOException("SPI_CS 未释放或首扇区不稳定；尚未擦写 Flash。");
            var original = new byte[Capacity];
            report("正在读取 16 MiB 写前备份", 0);
            for (int offset = 0; offset < Capacity; offset += Sector)
            {
                Buffer.BlockCopy(readSector(offset), 0, original, offset, Sector);
                if ((offset & 0xfffff) == 0) report("正在读取 16 MiB 写前备份", offset * 100 / Capacity);
            }
            if (!Equal(original, 0, stable, 0, Sector) || !Equal(original, 0, readSector(0), 0, Sector) ||
                !Equal(original, Capacity - Sector, readSector(Capacity - Sector), 0, Sector))
                throw new IOException("Flash 写前备份的首尾扇区复核失败。");
            using (var file = new FileStream(backupFile, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            { file.Write(original, 0, original.Length); file.Flush(true); }
            string hash = Hash(original);
            if (new FileInfo(backupFile).Length != Capacity || Hash(File.ReadAllBytes(backupFile)) != hash)
                throw new IOException("备份文件写后 SHA-256 校验失败；尚未擦写 Flash。");
            using (var file = new FileStream(Path.ChangeExtension(backupFile, ".sha256"), FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                var line = Encoding.UTF8.GetBytes(hash + "  " + Path.GetFileName(backupFile) + "\r\n");
                file.Write(line, 0, line.Length); file.Flush(true);
            }
            onBackupVerified?.Invoke();
            report("16 MiB 写前备份已校验", 100);
            binding();
            int changed = 0;
            report("正在写入差异扇区", 0);
            for (int offset = 0; offset < image.Length; offset += Sector)
            {
                if ((offset & 0x7ffff) == 0) { binding(); report("正在写入差异扇区", offset * 100 / image.Length); }
                if (Equal(original, offset, image, offset, Sector)) continue;
                WriteSector(scsi, original, image, offset, binding, delay, report);
                ++changed;
            }
            binding();
            CommandWithRetry(scsi, 0xfc09, Address(0x00ac6900, -1, null), null, 16, true, binding, delay, report, "切换回读校验模式");
            report("逐字节回读镜像及未写区域", 0);
            for (int offset = 0; offset < Capacity; offset += Sector)
            {
                if ((offset & 0xfffff) == 0) report("逐字节回读镜像及未写区域", offset * 100 / Capacity);
                if (!Equal(readSector(offset), 0, offset < image.Length ? image : original, offset, Sector))
                    throw new IOException(String.Format("Flash 回读不一致，停止启动：0x{0:X8}", offset));
            }
            binding();
            report($"已写入 {changed} 个扇区，镜像和保留区逐字节一致", 100);
            report("FLASH_VERIFY_OK", 100);
            if (runAppAfterVerify)
            {
                try { Command(scsi, 0xfc0c, Address(1, -1, null), null, 16, true); }
                catch (Win32Exception ex)
                {
                    // The chip may reset immediately upon accepting 0xFC0C before Windows completes the status stage.
                    if (ex.NativeErrorCode != 2 && ex.NativeErrorCode != 21 && ex.NativeErrorCode != 31 &&
                        ex.NativeErrorCode != 433 && ex.NativeErrorCode != 1167) throw;
                }
            }
    }

    private static bool Same(string a, string b) { return String.Equals(a, b, StringComparison.OrdinalIgnoreCase); }
    private static bool HasText(byte[] data, int offset, string text) { return Encoding.ASCII.GetString(data, offset, text.Length) == text; }
    internal static bool ImageValid(byte[] data)
    {
        return data != null && data.Length > 0 && data.Length <= MaxImage && data.Length % Sector == 0 &&
            HasText(data, 4, "0.01") && HasText(data, 0x10, "AC792N_STORY") && data[0x1c] == 0xff;
    }
    private static bool AllFF(byte[] data, int offset, int size)
    { for (int i = 0; i < size; ++i) if (data[offset + i] != 0xff) return false; return true; }
    private static bool Equal(byte[] a, int aa, byte[] b, int bb, int size)
    { for (int i = 0; i < size; ++i) if (a[aa + i] != b[bb + i]) return false; return true; }
    private static bool IsFloating(byte[] data)
    { for (int i = 0; i <= 64 - Floating.Length; ++i) if (Equal(data, i, Floating, 0, Floating.Length)) return true; return false; }
    private static bool NeedsErase(byte[] original, byte[] image, int sector)
    {
        return NeedsErase(original, sector, image, sector);
    }
    private static bool NeedsErase(byte[] current, int currentOffset, byte[] target, int targetOffset)
    {
        // Write only erased pages or erase the containing sector first, matching the macOS protocol.
        for (int delta = 0; delta < Sector; delta += Page)
            if (!Equal(current, currentOffset + delta, target, targetOffset + delta, Page) && !AllFF(current, currentOffset + delta, Page)) return true;
        return false;
    }
    private static void WriteSector(IScsiTransport scsi, byte[] original, byte[] image, int offset,
        Action binding, Action<int> delay, Action<string, int> report)
    {
        byte[] current = null;
        for (int attempt = 0; ; ++attempt)
        {
            try
            {
                bool erase = current == null
                    ? NeedsErase(original, offset, image, offset)
                    : NeedsErase(current, 0, image, offset);
                if (erase) Command(scsi, 0xfb01, Address(offset, -1, null), null, 16, true);
                for (int delta = 0; delta < Sector; delta += Page)
                {
                    int page = offset + delta;
                    if (AllFF(image, page, Page)) continue;
                    if (!erase)
                    {
                        bool alreadySame = current == null
                            ? Equal(original, page, image, page, Page)
                            : Equal(current, delta, image, page, Page);
                        if (alreadySame) continue;
                    }
                    var data = new byte[Page];
                    Buffer.BlockCopy(image, page, data, 0, Page);
                    Command(scsi, 0xfb04, Address(page, Page, data), data, 0, false);
                }
                return;
            }
            catch (Win32Exception ex)
            {
                if (ex.NativeErrorCode != 31 || attempt == 5) throw new FlashWriteException(offset, ex);
                current = RecoverWriteSector(scsi, image, offset, attempt, ex, binding, delay, report);
                if (current == null) return;
            }
            catch (IOException ex)
            {
                if (attempt == 5) throw new FlashWriteException(offset, ex);
                current = RecoverWriteSector(scsi, image, offset, attempt, ex, binding, delay, report);
                if (current == null) return;
            }
        }
    }
    private static byte[] RecoverWriteSector(IScsiTransport scsi, byte[] image, int offset, int attempt, Exception cause,
        Action binding, Action<int> delay, Action<string, int> report)
    {
        report(String.Format("扇区 0x{0:X8} 遇 USB 轮询瞬断，原位回读并自动续写 ({1}/5)", offset, attempt + 1), offset * 100 / image.Length);
        delay(Math.Max(180, 150 * (attempt + 1)));
        try
        {
            binding();
            CommandWithRetry(scsi, 0xfc09, Address(0x00ac6900, -1, null), null, 16, true, binding, delay, report, "恢复读模式");
            var live = ReadSector(scsi, offset, binding, delay, report);
            if (Equal(live, 0, image, offset, Sector)) return null;
            return live;
        }
        catch (IOException) { throw new FlashWriteException(offset, cause); }
        catch (Win32Exception) { throw new FlashWriteException(offset, cause); }
    }
    private static byte[] InquiryWithRetry(IScsiTransport scsi, Action binding, Action<int> delay, Action<string, int> report)
    {
        for (int attempt = 0; ; ++attempt)
        {
            try { return scsi.Transfer(new byte[] { 0x12, 0, 0, 0, 36, 0 }, null, 36); }
            catch (Win32Exception ex)
            {
                if (ex.NativeErrorCode != 31 || attempt == 5) throw;
                report("SCSI INQUIRY 遇 USB 瞬断，重新绑定后重试", 0);
                delay(150 * (attempt + 1));
                binding();
            }
        }
    }
    private static byte[] CommandWithRetry(IScsiTransport scsi, int command, byte[] args, byte[] outgoing, int incoming, bool echo,
        Action binding, Action<int> delay, Action<string, int> report, string label)
    {
        for (int attempt = 0; ; ++attempt)
        {
            try { return Command(scsi, command, args, outgoing, incoming, echo); }
            catch (Win32Exception ex)
            {
                bool probeTimeout = command == 0xfc0a && ex.NativeErrorCode == 121;
                if ((!probeTimeout && ex.NativeErrorCode != 31) || attempt == 5) throw;
                report(label + "遇 USB 瞬断，重新绑定后重试", 0);
                delay(150 * (attempt + 1));
                binding();
            }
        }
    }
    private static byte[] ReadSector(IScsiTransport scsi, int offset, Action binding, Action<int> delay, Action<string, int> report)
    {
        const int retries = 5;
        var args = Address(offset, Sector, null);
        for (int attempt = 0; ; ++attempt)
        {
            byte[] data;
            try
            {
                data = Command(scsi, 0xfd05, args, null, Sector, false);
                if (attempt != 0)
                {
                    var confirm = Command(scsi, 0xfd05, args, null, Sector, false);
                    if (!Equal(data, 0, confirm, 0, Sector))
                        throw new IOException(String.Format("FD05 扇区 0x{0:X8} 两次重读内容不一致，停止。", offset));
                }
            }
            catch (Win32Exception ex)
            {
                // Only FD05 is replayed here. A timeout does not tell us whether a write completed.
                int code = ex.NativeErrorCode;
                if ((code != 31 && code != 121) || attempt == retries)
                    throw new IOException(String.Format("FD05 读取 Flash 扇区 0x{0:X8} 失败，已重试 {1} 次：{2}", offset, attempt, ex.Message), ex);
                int wait = (code == 121 ? 300 : 150) * (attempt + 1);
                report(String.Format("FD05 扇区 0x{0:X8} Win32 {1}，{2} ms 后核对原板并重读 ({3}/{4})",
                    offset, code, wait, attempt + 1, retries), offset * 100 / Capacity);
                delay(wait);
                binding();
                continue;
            }
            if (attempt != 0)
                report(String.Format("FD05 扇区 0x{0:X8} 两次重读一致，继续校验", offset), offset * 100 / Capacity);
            return data;
        }
    }
    private static byte[] Address(int address, int size, byte[] payload)
    {
        var args = new byte[payload != null ? 9 : size < 0 ? 4 : 6];
        args[0] = (byte)(address >> 24); args[1] = (byte)(address >> 16); args[2] = (byte)(address >> 8); args[3] = (byte)address;
        if (size >= 0) { args[4] = (byte)(size >> 8); args[5] = (byte)size; }
        if (payload != null) { int crc = Crc(payload); args[7] = (byte)crc; args[8] = (byte)(crc >> 8); }
        return args;
    }
    private static int Crc(byte[] bytes)
    {
        int crc = 0;
        foreach (byte b in bytes)
        { crc ^= b << 8; for (int i = 0; i < 8; ++i) crc = ((crc << 1) ^ ((crc & 0x8000) != 0 ? 0x1021 : 0)) & 0xffff; }
        return crc;
    }
    private static byte[] Cdb(int command, byte[] args)
    {
        var cdb = new byte[16];
        for (int i = 0; i < cdb.Length; ++i) cdb[i] = 0xff;
        cdb[0] = (byte)(command >> 8); cdb[1] = (byte)command;
        if (args != null) Buffer.BlockCopy(args, 0, cdb, 2, args.Length);
        return cdb;
    }
    private static byte[] Command(IScsiTransport scsi, int command, byte[] args, byte[] outgoing, int incoming, bool echo)
    {
        var data = scsi.Transfer(Cdb(command, args), outgoing, incoming);
        if (echo && (data[0] != (byte)(command >> 8) || data[1] != (byte)command))
            throw new IOException(String.Format("WL83 指令 0x{0:X4} 回包与请求不匹配。", command));
        return data;
    }

    private sealed class Scsi : IScsiTransport, IDisposable
    {
        private readonly SafeFileHandle handle;
        private IntPtr data;
        private const uint PassThroughDirect = 0x4d014, QueryProperty = 0x2d1400;
        // Native SCSI_PASS_THROUGH_DIRECT; validate the ABI independently of packet packing.
        [StructLayout(LayoutKind.Sequential)]
        private struct SptdLayout
        {
            public ushort Length;
            public byte ScsiStatus, PathId, TargetId, Lun, CdbLength, SenseInfoLength, DataIn;
            public uint DataTransferLength, TimeOutValue;
            public IntPtr DataBuffer;
            public uint SenseInfoOffset;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Cdb;
        }
        private static int Offset(string field) { return Marshal.OffsetOf(typeof(SptdLayout), field).ToInt32(); }
        private static readonly int Header = Marshal.SizeOf(typeof(SptdLayout));
        private static readonly int DataPointer = Offset("DataBuffer");
        private static readonly int SensePointer = Offset("SenseInfoOffset");
        private static readonly int CdbOffset = Offset("Cdb");
        internal static void CheckLayout()
        {
            bool x64 = IntPtr.Size == 8;
            if (Header != (x64 ? 56 : 44) || DataPointer != (x64 ? 24 : 20) || SensePointer != (x64 ? 32 : 24) ||
                CdbOffset != (x64 ? 36 : 28) || Offset("ScsiStatus") != 2 || Offset("DataIn") != 8 ||
                Offset("DataTransferLength") != 12 || Offset("TimeOutValue") != 16) throw new Exception("SPTD native layout mismatch");
        }
        internal Scsi(string path)
        {
            CheckLayout();
            handle = CreateFile(path, 0xc0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
            try
            {
                if (handle.IsInvalid) throw Error("无法打开选中的 WL83 磁盘（需要 Windows 管理员和支持 SPTD 的驱动）");
                byte[] query = new byte[12], descriptor = new byte[128];
                query[0] = 1; // StorageAdapterProperty / PropertyStandardQuery
                int got;
                if (!Query(handle, QueryProperty, query, query.Length, descriptor, descriptor.Length, out got, IntPtr.Zero) || got < 24 ||
                    BitConverter.ToUInt32(descriptor, 8) < Sector || BitConverter.ToUInt32(descriptor, 16) > Sector - 1)
                    throw new IOException("Windows 存储适配器不支持所需的对齐或 SPTD 传输长度；不写入。");
                data = VirtualAlloc(IntPtr.Zero, new UIntPtr(Sector), 0x3000, 4);
                if (data == IntPtr.Zero) throw Error("无法分配页对齐 SPTD 缓冲");
            }
            catch { Dispose(); throw; }
        }
        public byte[] Transfer(byte[] cdb, byte[] outgoing, int incoming)
        {
            int length = outgoing == null ? incoming : outgoing.Length;
            if (length < 0 || length > Sector || (outgoing != null && incoming != 0)) throw new ArgumentException("SPTD transfer length");
            if (length != 0) Marshal.Copy(outgoing ?? new byte[length], 0, data, length);
            var packet = new byte[Header + 32];
            packet[0] = (byte)Header; packet[6] = (byte)cdb.Length; packet[7] = 32;
            packet[8] = (byte)(incoming > 0 ? 1 : outgoing != null ? 0 : 2);
            Buffer.BlockCopy(BitConverter.GetBytes(length), 0, packet, 12, 4);
            Buffer.BlockCopy(BitConverter.GetBytes(5), 0, packet, 16, 4);
            if (length != 0)
            {
                var pointer = IntPtr.Size == 8 ? BitConverter.GetBytes(data.ToInt64()) : BitConverter.GetBytes(data.ToInt32());
                Buffer.BlockCopy(pointer, 0, packet, DataPointer, pointer.Length);
            }
            Buffer.BlockCopy(BitConverter.GetBytes(Header), 0, packet, SensePointer, 4);
            Buffer.BlockCopy(cdb, 0, packet, CdbOffset, cdb.Length);
            string name = String.Format("WL83 SPTD CDB {0:X2}{1:X2}", cdb[0], cdb[1]);
            var pin = GCHandle.Alloc(packet, GCHandleType.Pinned);
            try
            {
                int got; var ptr = pin.AddrOfPinnedObject();
                if (!Control(handle, PassThroughDirect, ptr, packet.Length, ptr, packet.Length, out got, IntPtr.Zero)) throw Error(name + " 被 Windows 驱动拒绝或传输失败；不替换驱动");
                if (got < Header || packet[2] != 0 || BitConverter.ToInt32(packet, 12) != length)
                    throw new IOException(String.Format("{0} 状态=0x{1:X2}，传输长度不完整或 SCSI 拒绝。", name, packet[2]));
            }
            finally { pin.Free(); }
            var result = new byte[incoming];
            if (incoming > 0) Marshal.Copy(data, result, 0, incoming);
            return result;
        }
        public void Dispose()
        {
            if (data != IntPtr.Zero) { VirtualFree(data, UIntPtr.Zero, 0x8000); data = IntPtr.Zero; }
            if (handle != null) handle.Dispose();
        }
        private static Win32Exception Error(string message)
        { int error = Marshal.GetLastWin32Error(); return new Win32Exception(error, message + " (Win32 " + error + ")"); }
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr security, uint creation, uint flags, IntPtr template);
        [DllImport("kernel32.dll", EntryPoint = "DeviceIoControl", SetLastError = true)]
        private static extern bool Control(SafeFileHandle handle, uint code, IntPtr input, int inLength, IntPtr output, int outLength, out int got, IntPtr overlapped);
        [DllImport("kernel32.dll", EntryPoint = "DeviceIoControl", SetLastError = true)]
        private static extern bool Query(SafeFileHandle handle, uint code, byte[] input, int inLength, [Out] byte[] output, int outLength, out int got, IntPtr overlapped);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr VirtualAlloc(IntPtr addr, UIntPtr size, uint type, uint protect);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool VirtualFree(IntPtr addr, UIntPtr size, uint type);
    }
}
