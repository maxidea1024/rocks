using System.Buffers.Binary;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 파일의 (크기, 수정 시각, 파일 ID)다(Docs/Design/UnityBuildPch.ko.md 4.3절). cache 검사는 셋이 모두 기록과 같을 때만 기록된 해시를
/// 믿고, 하나라도 다르거나 읽지 못하면 내용을 다시 해시한다. 파일 ID는 Windows에서 볼륨 일련번호와 파일 색인, 그 밖에서는 장치와
/// inode다. 파일 ID를 얻지 못하는 호스트에서는 <see cref="TryGet"/>이 거짓이라 언제나 다시 해시한다(느릴 뿐 판정은 같다).
/// Windows에서는 파일을 읽기 권한으로 열지 않는다. 그렇게 열면 파일마다 수백 µs가 든다(4.6절).
/// </summary>
internal readonly record struct FileIdentity(long Size, long ModifiedTicks, string FileId)
{
    public static bool TryGet(string path, out FileIdentity identity) => TryGet(path, out identity, out _);

    /// <summary>
    /// 빌드 입력의 해시를 기억할 때 쓰는 정체다. 셋에 더해 바뀐 시각(Windows의 ChangeTime, 그 밖의 ctime)을 한 번에 함께 묻는다. 크기와 수정 시각이 같은 파일을
    /// 덮어써 복사하거나, 고친 뒤 수정 시각을 되돌리면 셋은 그대로이고 이 값만 달라진다. 출력 판정은 셋만 본다: 이름을 바꿔 게시하는 것만으로도 이 값이 달라진다.
    /// 바뀐 시각을 주지 않는 파일 시스템(FAT 등)에서는 거짓이고, 부르는 쪽은 기억하지 않고 매번 해시한다.
    /// </summary>
    public static bool TryGetInput(string path, out FileStamp stamp)
    {
        bool known = TryGet(path, out FileIdentity identity, out long changed) && identity.FileId.Length != 0 && changed != 0;
        stamp = known ? new(identity.Size, identity.ModifiedTicks, identity.FileId, changed) : default;
        return known;
    }

    private static bool TryGet(string path, out FileIdentity identity, out long changed)
    {
        identity = default;
        changed = 0;
        try
        {
            if (OperatingSystem.IsWindows())
            {
                // Win32 함수를 직접 부르므로 MAX_PATH를 넘는 경로는 확장 길이 경로로 바꾼다.
                string name = path.Length < WindowsPath.ShortPathLimit ? path : WindowsPath.Extended(path);
                return TryGetByName(name, out identity, out changed) || TryGetByHandle(name, out identity, out changed);
            }

            var file = new FileInfo(path);
            if (!file.Exists || !TryUnixFileId(path, out string fileId, out changed))
            {
                return false;
            }

            identity = new(file.Length, file.LastWriteTimeUtc.Ticks, fileId);
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or DllNotFoundException or EntryPointNotFoundException)
        {
            return false;
        }
    }

    /// <summary>
    /// 파일을 열지 않고 이름으로 묻는다(Windows 11 24H2부터). 함수가 없거나, 실패했거나, 링크면 거짓이고 <see cref="TryGetByHandle"/>이 답한다.
    /// </summary>
    internal static bool TryGetByName(string path, out FileIdentity identity, out long changed)
    {
        identity = default;
        changed = 0;
        if (!PathProbe.TryStat(path, out PathStat information))
        {
            return false;
        }

        // 링크는 가리키는 파일의 값이어야 한다. 이름으로 물으면 링크 자신의 값이 온다.
        if ((information.FileAttributes & (uint)(FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0)
        {
            return false;
        }

        // 볼륨 번호나 파일 ID를 0으로 주는 기계가 있었다(Docs/Design/BuildReuse 9.5절 BT-A2). 그 값으로는 파일을 가리지 못하므로 핸들로 묻는다.
        if (information.VolumeSerialNumber == 0 || information.FileId == 0)
        {
            return false;
        }

        // 핸들로 물은 볼륨 일련번호는 32 bit다. 여기 오는 64 bit 값의 아래쪽이 그 값이다.
        identity = new(information.EndOfFile, information.LastWriteTime,
            IdText((uint)information.VolumeSerialNumber, (uint)(information.FileId >> 32), (uint)information.FileId));
        changed = information.ChangeTime;
        return true;
    }

    /// <summary>속성 권한만으로 열어 묻는다. 링크는 끝까지 따라간다.</summary>
    internal static bool TryGetByHandle(string path, out FileIdentity identity, out long changed)
    {
        identity = default;
        changed = 0;
        using SafeFileHandle handle = CreateFileW(path, FileReadAttributes, ShareAll, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero);
        if (handle.IsInvalid || !GetFileInformationByHandle(handle, out ByHandleFileInformation information))
        {
            return false;
        }

        long size = ((long)information.FileSizeHigh << 32) | information.FileSizeLow;
        long modified = ((long)information.LastWriteTimeHigh << 32) | information.LastWriteTimeLow;
        identity = new(size, modified, IdText(information.VolumeSerialNumber, information.FileIndexHigh, information.FileIndexLow));
        changed = GetFileInformationByHandleEx(handle, FileBasicInfo, out BasicInformation basic, (uint)Marshal.SizeOf<BasicInformation>()) ? basic.ChangeTime : 0;
        return true;
    }

    private static string IdText(uint volume, uint high, uint low) => FormattableString.Invariant($"{volume:x8}:{high:x8}{low:x8}");

    private const uint FileReadAttributes = 0x80;

    private const uint ShareAll = 0x7;

    private const uint OpenExisting = 3;

    // FILE_INFO_BY_HANDLE_CLASS의 값이다(minwinbase.h).
    private const int FileBasicInfo = 0;

    // struct stat의 st_dev는 offset 0, st_ino는 offset 8의 64 bit다(Linux x86_64·aarch64, macOS의 64 bit inode 배치). macOS는 st_dev가
    // 32 bit이고 그 뒤 mode·nlink가 이어지므로 앞 4 byte만 장치로 읽는다. macOS x86_64의 64 bit inode 배치는 기호 stat$INODE64다.
    private const int StatBufferBytes = 512;

    private const int StatInodeOffset = 8;

    // 바뀐 시각(ctime — 64 bit 초와 64 bit 나노초)의 자리다.
    private const int LinuxStatChangedOffset = 104;

    private const int MacStatChangedOffset = 64;

    private static bool TryUnixFileId(string path, out string fileId, out long changed)
    {
        fileId = "";
        changed = 0;
        byte[] buffer = new byte[StatBufferBytes];
        bool mac = OperatingSystem.IsMacOS();
        int result = mac && RuntimeInformation.ProcessArchitecture == Architecture.X64 ? StatInode64(path, buffer) : StatPlain(path, buffer);
        if (result != 0)
        {
            return false;
        }

        ulong device = mac ? BinaryPrimitives.ReadUInt32LittleEndian(buffer) : BinaryPrimitives.ReadUInt64LittleEndian(buffer);
        ulong inode = BinaryPrimitives.ReadUInt64LittleEndian(buffer.AsSpan(StatInodeOffset));
        fileId = FormattableString.Invariant($"{device:x}:{inode:x}");
        ReadOnlySpan<byte> time = buffer.AsSpan(mac ? MacStatChangedOffset : LinuxStatChangedOffset);
        changed = DateTime.UnixEpoch.Ticks + BinaryPrimitives.ReadInt64LittleEndian(time) * TimeSpan.TicksPerSecond +
            BinaryPrimitives.ReadInt64LittleEndian(time[sizeof(long)..]) / TimeSpan.NanosecondsPerTick;
        return true;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct ByHandleFileInformation
    {
        public uint FileAttributes;
        public uint CreationTimeLow;
        public uint CreationTimeHigh;
        public uint LastAccessTimeLow;
        public uint LastAccessTimeHigh;
        public uint LastWriteTimeLow;
        public uint LastWriteTimeHigh;
        public uint VolumeSerialNumber;
        public uint FileSizeHigh;
        public uint FileSizeLow;
        public uint NumberOfLinks;
        public uint FileIndexHigh;
        public uint FileIndexLow;
    }

    // FILE_BASIC_INFO다.
    [StructLayout(LayoutKind.Sequential)]
    private struct BasicInformation
    {
        public long CreationTime;
        public long LastAccessTime;
        public long LastWriteTime;
        public long ChangeTime;
        public uint FileAttributes;
    }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetFileInformationByHandle(SafeFileHandle file, out ByHandleFileInformation information);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetFileInformationByHandleEx(SafeFileHandle file, int informationClass, out BasicInformation information, uint size);

    [DllImport("libc", EntryPoint = "stat", SetLastError = true)]
    private static extern int StatPlain([MarshalAs(UnmanagedType.LPUTF8Str)] string path, byte[] buffer);

    [DllImport("libc", EntryPoint = "stat$INODE64", SetLastError = true)]
    private static extern int StatInode64([MarshalAs(UnmanagedType.LPUTF8Str)] string path, byte[] buffer);
}
