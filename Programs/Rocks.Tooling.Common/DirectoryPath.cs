namespace Rocks.Tooling.Common;

/// <summary>
/// 디렉터리 포함 판정이다. 저장소 도구가 "이 경로가 그 루트 안인가"를 물을 때 쓴다.
/// <para>
/// <c>Path.TrimEndingDirectorySeparator(root) + Path.DirectorySeparatorChar</c>로 접두를 만들면 드라이브 루트(<c>W:\</c> —
/// subst 작업 사본)·POSIX <c>/</c>·장치 경로 루트(<c>\\?\W:\</c>)는 구분자가 지워지지 않아 <c>W:\\</c>가 되고, 그 아래 어떤 경로와도
/// 맞지 않는다. 이 클래스는 전체 경로가 이미 구분자로 끝나면 그대로 두고, 아니면 구분자 하나를 붙여 접두를 만든다.
/// </para>
/// <para>
/// 두 인자 모두 <see cref="Path.GetFullPath(string)"/>로 정규화한다(상대 경로는 현재 디렉터리 기준, Windows의 <c>/</c>는 <c>\</c>).
/// symlink·junction·8.3 짧은 이름은 풀지 않는다 — 철자 비교다(<c>\\?\W:\a</c>와 <c>W:\</c>처럼 철자 형식이 섞이면 거짓). 비교는
/// Windows에서 대소문자 무시, 그 밖에서 구분한다(macOS의 <c>Path.GetRelativePath</c>는 대소문자를 무시하므로 철자가 섞이면 둘의
/// 판정이 다를 수 있다).
/// </para>
/// 예: <c>DirectoryPath.IsAtOrUnder(@"W:\Core\A.h", @"W:\")</c>는 참, <c>DirectoryPath.IsAtOrUnder(@"C:\work\rocks2", @"C:\work\rocks")</c>는 거짓.
/// </summary>
public static class DirectoryPath
{
    /// <summary>경로 철자 비교 방식이다(Windows는 대소문자 무시, 그 밖은 구분).</summary>
    public static StringComparison Comparison => OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;

    /// <summary>
    /// path의 전체 경로다 — <see cref="Path.GetFullPath(string)"/>와 같은 값이다. path가 이미 정규화된 전체 경로(Windows는 <c>X:\</c>로
    /// 시작하고 <c>/</c>·빈 이름·<c>.</c>·<c>..</c>·점이나 공백으로 끝나는 이름이 없는 것, 그 밖은 <c>/</c>로 시작하고 빈 이름·<c>.</c>·
    /// <c>..</c>이 없는 것)면 OS를 부르지 않고 그대로 돌려준다. 그 밖(상대 경로·UNC·장치 경로·정규화가 필요한 철자)은 GetFullPath다.
    /// Windows의 GetFullPath(GetFullPathNameW)는 프로세스 전역 잠금을 잡아 병렬 호출이 줄을 선다 — 빌드 계획이 경로마다 부르는 곳은 이것을
    /// 쓴다(no-op 빌드에서 5초 남짓이었다, Docs/Design/BuildReuse 9.2절). 예: <c>Full(@"C:\a\b.h")</c>는 같은 문자열,
    /// <c>Full(@"C:\a\..\b.h")</c>는 <c>C:\b.h</c>. path가 비었거나 잘못된 경로면 GetFullPath의 예외다.
    /// </summary>
    public static string Full(string path)
    {
        if (IsNormalizedFull(path))
        {
            return path;
        }

        // Windows의 GetFullPath는 /를 \로 바꾼다. 바꾼 철자가 정규화된 전체 경로면 그것이 GetFullPath의 값이다(규칙 경로는 /를 쓴다).
        if (OperatingSystem.IsWindows() && path.Contains('/'))
        {
            string separated = path.Replace('/', '\\');
            if (IsNormalizedFull(separated))
            {
                return separated;
            }
        }

        return Path.GetFullPath(path);
    }

    /// <summary>
    /// <see cref="Path.GetFullPath(string, string)"/>와 같은 값이다: path가 완전한 경로면 <see cref="Full(string)"/>, 아니면 basePath(전체
    /// 경로) 기준이다. 예: <c>Full("Core", @"C:\work\rocks")</c>는 <c>C:\work\rocks\Core</c>.
    /// </summary>
    public static string Full(string path, string basePath)
    {
        if (Path.IsPathFullyQualified(path))
        {
            return Full(path);
        }

        // 뿌리가 없는 상대 경로(드라이브·구분자로 시작하지 않음)는 GetFullPath(Combine(basePath, path))와 같다. 이어 붙인 철자가 빠른 길에
        // 들면 OS를 부르지 않는다.
        if (!Path.IsPathRooted(path) && Path.IsPathFullyQualified(basePath))
        {
            string joined = Path.Join(basePath, path);
            if (IsNormalizedFull(joined))
            {
                return joined;
            }

            if (OperatingSystem.IsWindows() && joined.Contains('/') && joined.Replace('/', '\\') is var separated && IsNormalizedFull(separated))
            {
                return separated;
            }
        }

        return Path.GetFullPath(path, basePath);
    }

    // GetFullPath가 바꾸지 않을 전체 경로인가다. 확신할 수 없는 꼴은 거짓이다(GetFullPath로 간다).
    private static bool IsNormalizedFull(string path)
    {
        bool windows = OperatingSystem.IsWindows();
        int start;
        if (windows)
        {
            if (path.Length < 3 || !char.IsAsciiLetter(path[0]) || path[1] != ':' || path[2] != '\\' || path.Contains('/') || path.Contains('\0'))
            {
                return false;
            }

            start = 3;
        }
        else
        {
            if (path.Length == 0 || path[0] != '/' || path.Contains('\0'))
            {
                return false;
            }

            start = 1;
        }

        char separator = Path.DirectorySeparatorChar;
        while (start < path.Length)
        {
            int next = path.IndexOf(separator, start);
            ReadOnlySpan<char> name = path.AsSpan(start, (next < 0 ? path.Length : next) - start);
            // 빈 이름(겹친 구분자)·.·..은 GetFullPath가 접는다. Windows는 이름 끝의 점·공백도 지운다. 끝 구분자 하나는 그대로 둔다.
            if (name.Length == 0 || name is "." or ".." || (windows && (name[^1] is '.' or ' ' || MayBeDeviceName(name))))
            {
                return false;
            }

            if (next < 0)
            {
                break;
            }

            start = next + 1;
        }

        return true;
    }

    // Windows 예약 장치 이름(CON·PRN·AUX·NUL·COM*·LPT*·CONIN$·CONOUT$, 확장자 붙은 꼴 포함)일 수 있는 이름이다. GetFullPath가 장치 경로로 바꿀 수
    // 있으므로 빠른 길에서 뺀다(넓게 잡는다 — 거짓 양성은 GetFullPath로 갈 뿐이다).
    private static bool MayBeDeviceName(ReadOnlySpan<char> name)
    {
        int dot = name.IndexOf('.');
        ReadOnlySpan<char> stem = dot < 0 ? name : name[..dot];
        return stem.Length is 3 or 4 && (stem.StartsWith("CON", StringComparison.OrdinalIgnoreCase) ||
            stem.StartsWith("PRN", StringComparison.OrdinalIgnoreCase) || stem.StartsWith("AUX", StringComparison.OrdinalIgnoreCase) ||
            stem.StartsWith("NUL", StringComparison.OrdinalIgnoreCase) || stem.StartsWith("COM", StringComparison.OrdinalIgnoreCase) ||
            stem.StartsWith("LPT", StringComparison.OrdinalIgnoreCase)) ||
            stem.Equals("CONIN$", StringComparison.OrdinalIgnoreCase) || stem.Equals("CONOUT$", StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>
    /// directory의 전체 경로를 구분자로 끝나게 돌려준다. 루트(<c>W:\</c>·<c>\\server\share\</c>·<c>/</c>)처럼 이미 구분자로 끝나면
    /// 그대로다. 예: <c>C:\work\rocks</c> → <c>C:\work\rocks\</c>, <c>W:\</c> → <c>W:\</c>. directory가 비었거나 잘못된 경로면
    /// <see cref="Path.GetFullPath(string)"/>의 예외(ArgumentException 등)다.
    /// </summary>
    public static string WithTrailingSeparator(string directory)
    {
        string full = Full(directory);
        return Path.EndsInDirectorySeparator(full) ? full : full + Path.DirectorySeparatorChar;
    }

    /// <summary>path가 root 자신이거나 그 아래면 참이다. 끝 구분자 유무는 무시한다(<c>W:\a\</c>와 <c>W:\a</c>는 같은 디렉터리).</summary>
    public static bool IsAtOrUnder(string path, string root) => Relation(path, root) != PathRelation.Outside;

    /// <summary>path가 root 아래이고 root 자신은 아니면 참이다. 루트 안의 파일·하위 디렉터리만 받는 검사에 쓴다.</summary>
    public static bool IsStrictlyUnder(string path, string root) => Relation(path, root) == PathRelation.Under;

    private enum PathRelation
    {
        Outside,
        Same,
        Under
    }

    // 두 전체 경로를 끝 구분자 없이(루트 W:\·/는 그대로) 비교한다. 비교용 문자열을 새로 만들지 않는다(빌드 계획이 경로마다 부른다 — no-op 빌드에서
    // 할당 1.7GB였다, Docs/Design/BuildReuse 9.2절).
    private static PathRelation Relation(string path, string root)
    {
        ReadOnlySpan<char> candidate = Path.TrimEndingDirectorySeparator(Full(path).AsSpan());
        ReadOnlySpan<char> prefix = Path.TrimEndingDirectorySeparator(Full(root).AsSpan());
        if (candidate.Equals(prefix, Comparison))
        {
            return PathRelation.Same;
        }

        if (candidate.Length <= prefix.Length || !candidate.StartsWith(prefix, Comparison))
        {
            return PathRelation.Outside;
        }

        // 루트(W:\·/)는 구분자로 끝나므로 그 뒤가 곧 아래다. 그 밖은 다음 글자가 구분자여야 한다(W:\a와 W:\ab는 다르다).
        return Path.EndsInDirectorySeparator(prefix) || candidate[prefix.Length] == Path.DirectorySeparatorChar ||
            candidate[prefix.Length] == Path.AltDirectorySeparatorChar ? PathRelation.Under : PathRelation.Outside;
    }
}
