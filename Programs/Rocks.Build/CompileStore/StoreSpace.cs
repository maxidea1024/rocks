using System.Runtime.InteropServices;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>저장소가 있는 드라이브의 크기와 빈 공간(byte)이다.</summary>
internal readonly record struct StoreSpace(long Free, long Total)
{
    /// <summary>
    /// 폴더가 실제로 놓인 드라이브를 잰다. 잴 수 없으면 null이다. 다른 드라이브를 가리키는 링크 아래의 폴더도 맞게 잰다(Windows의 <see cref="DriveInfo"/>는
    /// 경로의 첫 글자만 본다).
    /// </summary>
    public static StoreSpace? Of(string directory)
    {
        // 저장소 폴더는 처음 넣을 때 생긴다. 있는 가장 가까운 폴더를 잰다.
        string? existing = directory;
        while (existing is not null && !PathProbe.IsDirectory(existing))
        {
            existing = Path.GetDirectoryName(existing);
        }

        if (existing is null)
        {
            return null;
        }

        if (OperatingSystem.IsWindows())
        {
            return GetDiskFreeSpaceExW(Path.EndsInDirectorySeparator(existing) ? existing : existing + Path.DirectorySeparatorChar, out ulong available, out ulong total, out _)
                ? new((long)available, (long)total) : null;
        }

        var drive = new DriveInfo(existing);
        return new(drive.AvailableFreeSpace, drive.TotalSize);
    }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetDiskFreeSpaceExW(string directory, out ulong available, out ulong total, out ulong free);
}
