using System.Runtime.InteropServices;

namespace Rocks.Tooling.Common;

/// <summary>
/// 경로에 무엇이 있는지 파일을 열지 않고 묻는다(Docs/Design/UnityBuildPch.ko.md 4.6절). 답은 <see cref="File.Exists"/>·<see cref="Directory.Exists"/>와 같다.
/// 그 둘은 있는 파일마다 디스크 필터(백신)를 거쳐, 필터가 바쁜 PC에서는 파일을 여는 것과 같은 수 ms가 든다. 같은 물음을 수천 번 넘게 하는 곳은 이것을 쓴다.
/// 이름으로 묻는 함수가 없는 호스트(Windows 11 24H2 전, 다른 OS)와 링크는 그 둘에게 넘긴다.
/// 사용 예: <c>if (PathProbe.IsFile(header)) { … }</c>
/// </summary>
public static class PathProbe
{
    // 이 Windows에 GetFileInformationByName이 없다. 한 번 확인하면 다시 부르지 않는다.
    private static volatile bool missing = !OperatingSystem.IsWindows();

    // FILE_INFO_BY_NAME_CLASS의 값이다(minwinbase.h).
    private const int FileStatBasicByNameInfo = 3;

    /// <summary>파일이 있는가다.</summary>
    public static bool IsFile(string? path) => Attributes(path) is FileAttributes found ? (found & FileAttributes.Directory) == 0 : File.Exists(path);

    /// <summary>폴더가 있는가다.</summary>
    public static bool IsDirectory(string? path) => Attributes(path) is FileAttributes found ? (found & FileAttributes.Directory) != 0 : Directory.Exists(path);

    /// <summary>
    /// 링크가 아닌 파일이나 폴더가 있다고 확실히 아는가다. 거짓은 모른다는 뜻이다(없거나, 링크이거나, 이름으로 물을 수 없는 호스트) — 부르는 쪽이
    /// <see cref="FileSystemInfo.ResolveLinkTarget"/>으로 묻는다.
    /// </summary>
    public static bool IsPlainEntry(string path) => Attributes(path) is not null;

    /// <summary>폴더가 없으면 만든다. 이미 있는 폴더는 열지 않는다(<see cref="Directory.CreateDirectory(string)"/>는 있어도 연다).</summary>
    public static void EnsureDirectory(string path)
    {
        if (!IsDirectory(path))
        {
            Directory.CreateDirectory(path);
        }
    }

    /// <summary>
    /// 파일 시스템이 지금 가진 값을 이름으로 묻는다(Windows 전용). 없거나, 묻지 못했거나, 그 함수가 없는 호스트면 거짓이다. 링크는 링크 자신의 값이다.
    /// </summary>
    /// <param name="path">Win32 함수에 그대로 넘기는 경로다. MAX_PATH를 넘으면 확장 길이 경로여야 한다.</param>
    public static bool TryStat(string path, out PathStat stat)
    {
        stat = default;
        if (missing)
        {
            return false;
        }

        try
        {
            return GetFileInformationByName(path, FileStatBasicByNameInfo, out stat, (uint)Marshal.SizeOf<PathStat>());
        }
        catch (Exception error) when (error is DllNotFoundException or EntryPointNotFoundException)
        {
            missing = true;
            return false;
        }
    }

    // 확실히 아는 것만 답한다. 그 밖은 null이고 부르는 쪽이 .NET에 묻는다: 링크, 긴 경로, 구분자나 공백·점으로 끝나는 철자(파일이면 .NET의 답이 다르다).
    private static FileAttributes? Attributes(string? path)
    {
        if (string.IsNullOrEmpty(path) || path.Length >= WindowsPath.ShortPathLimit || path[^1] is '\\' or '/' or ' ' or '.' || path.Contains('\0') ||
            !TryStat(path, out PathStat stat))
        {
            return null;
        }

        var attributes = (FileAttributes)stat.FileAttributes;
        return (attributes & FileAttributes.ReparsePoint) != 0 ? null : attributes;
    }

    [DllImport("api-ms-win-core-file-l2-1-4.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetFileInformationByName(string name, int informationClass, out PathStat information, uint size);
}

/// <summary>Windows의 <c>FILE_STAT_BASIC_INFORMATION</c>이다(winnt.h). <see cref="PathProbe.TryStat"/>이 채운다.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct PathStat
{
    public long FileId;
    public long CreationTime;
    public long LastAccessTime;
    public long LastWriteTime;
    public long ChangeTime;
    public long AllocationSize;
    public long EndOfFile;
    public uint FileAttributes;
    public uint ReparseTag;
    public uint NumberOfLinks;
    public uint DeviceType;
    public uint DeviceCharacteristics;
    public uint Reserved;
    public long VolumeSerialNumber;
    public ulong FileId128Low;
    public ulong FileId128High;
}
