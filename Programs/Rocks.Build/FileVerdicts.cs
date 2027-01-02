using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 파일 내용만으로 정해지는 판정을 빌드 사이에 기억한다(Docs/Design/BuildReuse 9.15절). 파일 정체와 판정 코드가 기억한 것과 같으면 파일을 열지 않는다.
/// 사용 예:
/// <code>
/// string verdict = FileVerdicts.Of(FileHashCache.HeaderMarks, header, Recognizer, static path => Judge(File.ReadAllBytes(path)));
/// </code>
/// </summary>
internal static class FileVerdicts
{
    // FILE_REMOTE_DEVICE(ntifs.h)다.
    private const uint RemoteDevice = 0x10;

    /// <summary>path의 판정이다.</summary>
    /// <param name="memory">판정을 담는 기억. 판정의 종류마다 따로 쓴다.</param>
    /// <param name="path">파일의 전체 경로.</param>
    /// <param name="recognizer">판정 코드의 정체(<see cref="RecognizerOf"/>). 달라지면 기억한 판정을 쓰지 않는다.</param>
    /// <param name="judge">파일을 읽고 판정하는 일. 오류는 그대로 나가고 기억하지 않는다.</param>
    public static string Of(FileHashCache memory, string path, string recognizer, Func<string, string> judge) => Stamp(path, recognizer) is FileStamp stamp
        ? memory.Get(path, stamp, judge, file => Stamp(file, recognizer))
        : judge(path);

    /// <summary>판정하는 코드가 든 어셈블리들의 정체다. 도구를 다시 지으면 달라진다.</summary>
    public static string RecognizerOf(params Type[] types) => string.Join('/', types.Select(type => type.Module.ModuleVersionId.ToString("N")));

    // 입력 해시의 정체에 바뀐 시각(NTFS의 ChangeTime)을 더한다. 덮어써 복사하거나 수정 시각을 되돌리면 크기·수정 시각·파일 ID가 그대로일 수 있지만 바뀐
    // 시각은 달라진다. 방금 쓴 파일인지도 이것으로 본다. 이 값을 믿을 수 없으면 null이라 늘 읽는다: 파일을 이름으로 묻지 못하는 호스트, 링크, 네트워크
    // 드라이브(서버가 지어낸 값일 수 있다), 바뀐 시각이 없는 파일 시스템(FAT).
    private static FileStamp? Stamp(string path, string recognizer)
    {
        if (!PathProbe.TryStat(path, out PathStat stat) || ((FileAttributes)stat.FileAttributes & (FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0 ||
            (stat.DeviceCharacteristics & RemoteDevice) != 0 || stat.ChangeTime <= 0 || stat.FileId == 0 || stat.VolumeSerialNumber == 0)
        {
            return null;
        }

        return new(stat.EndOfFile, stat.ChangeTime, FormattableString.Invariant($"{stat.VolumeSerialNumber:x}:{stat.FileId:x}/{stat.LastWriteTime:x}/{recognizer}"));
    }
}
