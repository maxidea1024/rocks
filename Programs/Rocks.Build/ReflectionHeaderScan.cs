using System.Buffers;
using System.Collections.Concurrent;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>모듈에서 찾은 리플렉션 헤더 하나다. Path는 절대 경로, Include는 그 헤더를 찾은 include 디렉터리 기준 철자(<c>/</c> 구분)다.</summary>
public sealed record ReflectionHeader(string Path, string Include, bool Private);

/// <summary>
/// 모듈의 리플렉션 헤더를 표지로 찾는다(Docs/Design/ReflectionFoundations.ko.md 1.10절 — UE UBT가 모듈 폴더의 헤더에서 줄 첫머리
/// <c>UCLASS</c>·<c>USTRUCT</c>·<c>UENUM</c>을 찾는 것과 같다). 모듈 규칙은 헤더 목록을 적지 않는다. 빌드(<c>MetadataLayout</c>)와 정책
/// 검사(<c>PolicyChecks.ReflectionAnnotations</c>)가 같은 판정을 쓴다.
/// <list type="bullet">
/// <item>표지: 주석(<c>//</c>·<c>/* */</c>)과 문자열·문자 리터럴(raw string 포함)의 내용, 전처리 지시문 줄(역슬래시로 이어진 줄 포함)을 지운
/// 줄이 공백 뒤 <c>ROCKS_CLASS(</c>·<c>ROCKS_STRUCT(</c>·<c>ROCKS_ENUM(</c>·<c>ROCKS_INTERFACE(</c>·<c>ROCKS_CONSTANT</c>(리플렉션 상수 —
/// Docs/Design/ReflectionHeaderParser.ko.md 6.2절)로 시작한다. 주석 속 예·매크로 정의·줄 중간의 철자는 표지가
/// 아니다. 어휘 판정이라 전처리 조건(<c>#if 0</c> 등) 안의 표지도 표지다.</item>
/// <item>범위: 모듈 폴더 안에 있는 public·private include 디렉터리의 <c>.h</c>를 재귀로 훑는다. 모듈 폴더 밖 include 디렉터리(서드파티)는
/// 훑지 않는다. 같은 파일을 두 디렉터리에서 찾으면 먼저 찾은 쪽(public)을 쓴다.</item>
/// <item>순서: 철자의 서수 정렬(같은 철자면 public 먼저)이라 같은 입력이면 같은 목록이다.</item>
/// </list>
/// 사용 예:
/// <code>
/// var found = ReflectionHeaderScan.Discover(moduleDirectory, module.PublicIncludeDirectories, module.PrivateIncludeDirectories);
/// bool reflected = ReflectionHeaderScan.HasMarkup(File.ReadAllText(path));
/// </code>
/// </summary>
public static class ReflectionHeaderScan
{
    // 줄 첫머리 리플렉션 선언 표지다(주석·리터럴·전처리 줄을 지운 텍스트의 한 줄).
    private static readonly Regex Markup = new(@"^[ \t]*ROCKS_(?:(?:CLASS|STRUCT|ENUM|INTERFACE)[ \t]*\(|CONSTANT\b)", RegexOptions.CultureInvariant | RegexOptions.Multiline,
        RegexLimits.MatchTimeout);

    // 리플렉션 헤더의 확장자다(대소문자를 구분한다 — 플랫폼마다 같은 결과).
    private const string HeaderExtension = ".h";

    // 모듈 폴더를 훑을 때 들어가지 않는 폴더 이름이다: 모듈 시험(모듈에 컴파일되지 않는다), 빌드 출력·저장·버전 관리, 외부 라이브러리.
    private static readonly HashSet<string> SkippedFolders = new(["Tests", "out", "Binaries", "Intermediate", "Saved", ".git", "ThirdParty"],
        StringComparer.OrdinalIgnoreCase);

    private static readonly StringComparer PathComparer =
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    private static readonly StringComparison PathComparison =
        OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;

    // 표지 낱말이다. 주석·리터럴·전처리 줄 지우기는 글자를 공백으로 바꿀 뿐 잇지 않으므로, 원문에 이 낱말이 하나도 없으면 표지도 없다 —
    // 대부분의 헤더를 지우기 없이 거른다(no-op 빌드가 모든 헤더를 훑는다, Docs/Design/BuildReuse 9.2절).
    private static readonly SearchValues<string> MarkupWords =
        SearchValues.Create(["ROCKS_CLASS", "ROCKS_STRUCT", "ROCKS_ENUM", "ROCKS_INTERFACE", "ROCKS_CONSTANT"], StringComparison.Ordinal);

    private const string ShaderParameterWord = "ROCKS_SHADER_PARAMETERS";

    // 표지 낱말에서 공통 머리 ROCKS_ 뒤의 꼬리다(파일 byte에서 거를 때 쓴다 — 낱말은 ASCII다).

    private static readonly string[] MarkupTails = ["CLASS", "STRUCT", "ENUM", "INTERFACE", "CONSTANT"];

    private static readonly string[] ShaderParameterTails = ["SHADER_PARAMETERS"];

    /// <summary>text(헤더 원문)에 리플렉션 선언 표지가 있는가다. 주석·리터럴·전처리 지시문 줄은 보지 않는다.</summary>
    public static bool HasMarkup(string text) =>
        text.AsSpan().ContainsAny(MarkupWords) && Markup.IsMatch(WithoutPreprocessorLines(CppSourceText.WithoutCommentsAndLiterals(text)));

    // 줄 첫머리 셰이더 파라미터 구조체 표지다(Docs/Design/ShaderSystem 16.2절 SSD49 — 리플렉션 표지와 같은 어휘 판정).
    private static readonly Regex ShaderParameterMarkup = new(@"^[ \t]*ROCKS_SHADER_PARAMETERS[ \t]*\(",
        RegexOptions.CultureInvariant | RegexOptions.Multiline, RegexLimits.MatchTimeout);

    /// <summary>text(헤더 원문)에 셰이더 파라미터 구조체 표지(ROCKS_SHADER_PARAMETERS)가 있는가다. 판정 규칙은 <see cref="HasMarkup"/>와 같다.</summary>
    public static bool HasShaderParameterMarkup(string text) =>
        text.Contains(ShaderParameterWord, StringComparison.Ordinal) &&
        ShaderParameterMarkup.IsMatch(WithoutPreprocessorLines(CppSourceText.WithoutCommentsAndLiterals(text)));

    /// <summary>header(헤더 파일의 내용)에 리플렉션이나 셰이더 파라미터 표지가 있는가다. 내용을 이미 읽은 검사가 쓴다.</summary>
    public static bool HasAnyMarkup(byte[] header) => MarksIn(header) != HeaderMarks.None;

    /// <summary>
    /// <see cref="Discover"/>와 같은 범위·순서로 셰이더 파라미터 구조체 헤더를 찾는다(MetaCompiler 셰이더 파라미터 모드의 입력 — 16.2절 SSD49).
    /// </summary>
    public static IReadOnlyList<ReflectionHeader> DiscoverShaderParameters(string moduleDirectory, IReadOnlyList<string> publicIncludeDirectories,
        IReadOnlyList<string> privateIncludeDirectories, SourceTreeSnapshot? snapshot = null) =>
        DiscoverMatching(moduleDirectory, publicIncludeDirectories, privateIncludeDirectories, HeaderMarks.ShaderParameters, snapshot ?? new());

    /// <summary>
    /// moduleDirectory(절대 경로) 안의 include 디렉터리에서 리플렉션 헤더를 찾는다. 반환 목록은 철자 순서다. 없는 디렉터리는 건너뛴다.
    /// snapshot을 주면 그 기억으로 읽는다(같은 트리를 여러 번 찾을 때). 생략하면 이 호출에서 새로 읽는다.
    /// </summary>
    public static IReadOnlyList<ReflectionHeader> Discover(string moduleDirectory, IReadOnlyList<string> publicIncludeDirectories,
        IReadOnlyList<string> privateIncludeDirectories, SourceTreeSnapshot? snapshot = null) =>
        DiscoverMatching(moduleDirectory, publicIncludeDirectories, privateIncludeDirectories, HeaderMarks.Reflection, snapshot ?? new());

    private static IReadOnlyList<ReflectionHeader> DiscoverMatching(string moduleDirectory, IReadOnlyList<string> publicIncludeDirectories,
        IReadOnlyList<string> privateIncludeDirectories, HeaderMarks wanted, SourceTreeSnapshot snapshot)
    {
        string module = Path.GetFullPath(moduleDirectory);
        return snapshot.Search([nameof(DiscoverMatching), wanted.ToString(), module, .. publicIncludeDirectories.Select(Path.GetFullPath), "",
            .. privateIncludeDirectories.Select(Path.GetFullPath)],
            () => DiscoverIn(module, publicIncludeDirectories, privateIncludeDirectories, wanted, snapshot));
    }

    private static IReadOnlyList<ReflectionHeader> DiscoverIn(string module, IReadOnlyList<string> publicIncludeDirectories,
        IReadOnlyList<string> privateIncludeDirectories, HeaderMarks wanted, SourceTreeSnapshot snapshot)
    {
        var seen = new HashSet<string>(PathComparer);
        var found = new List<ReflectionHeader>();
        foreach ((IReadOnlyList<string> directories, bool isPrivate) in new[] { (publicIncludeDirectories, false), (privateIncludeDirectories, true) })
        {
            foreach (string directory in directories.Select(Path.GetFullPath))
            {
                if (!IsInside(directory, module) || snapshot.Directory(directory) is null)
                {
                    continue;
                }

                foreach (string full in Headers(directory, [], snapshot))
                {
                    if (!seen.Add(full) || (snapshot.Marks(full, MarksOf) & wanted) == 0)
                    {
                        continue;
                    }

                    found.Add(new(full, Path.GetRelativePath(directory, full).Replace('\\', '/'), isPrivate));
                }
            }
        }

        return [.. found.OrderBy(header => header.Include, StringComparer.Ordinal).ThenBy(header => header.Private)];
    }

    /// <summary>
    /// moduleDirectory 아래의 표지 헤더 가운데 include 디렉터리(scanned) 밖에 있는 것이다. 그 헤더는 생성 헤더가 원본을 포함할 철자가 없고
    /// 빌드가 찾지도 않으므로(조용히 빠진다) 빌드가 거부한다(1.10절). 모듈 시험·빌드 출력·외부 라이브러리 폴더(<see cref="SkippedFolders"/>)와
    /// excluded(모듈 폴더 안의 다른 모듈 폴더)에는 들어가지 않는다.
    /// </summary>
    public static IReadOnlyList<string> MarkedOutside(string moduleDirectory, IEnumerable<string> scanned, IEnumerable<string> excluded,
        SourceTreeSnapshot? snapshot = null)
    {
        snapshot ??= new();
        string root = Path.GetFullPath(moduleDirectory);
        if (snapshot.Directory(root) is null)
        {
            return [];
        }

        string[] skipped = [.. scanned.Concat(excluded).Select(Path.GetFullPath)];
        // 시작 폴더 자체가 제외 폴더 안이면(다른 모듈 폴더 안의 include 디렉터리) 훑을 것이 없다.
        if (skipped.Any(skip => IsInside(root, skip)))
        {
            return [];
        }

        return snapshot.Search<string>([nameof(MarkedOutside), root, .. skipped],
            () => [.. Headers(root, skipped, snapshot).Where(path => (snapshot.Marks(path, MarksOf) & HeaderMarks.Reflection) != 0)
                .Order(StringComparer.Ordinal)]);
    }

    /// <summary>
    /// moduleDirectories(절대 경로)의 헤더를 나란히 읽어 표지를 snapshot에 채운다. 뒤의 찾기는 모듈마다 차례로 도므로, 여기서 읽어 두지 않으면
    /// 헤더 수천 개를 하나씩 연다. 결과는 바뀌지 않는다: 읽지 못한 것은 넘어가고, 그 헤더를 쓰는 찾기가 같은 오류를 낸다.
    /// </summary>
    /// <param name="moduleDirectories">읽을 모듈 폴더. <see cref="SkippedFolders"/> 이름의 폴더와 디렉터리 링크에는 들어가지 않는다.</param>
    /// <param name="excluded">들어가지 않을 폴더(다른 모듈의 폴더). moduleDirectories에 든 폴더는 그 차례에 읽는다.</param>
    /// <param name="snapshot">채울 기억.</param>
    public static void ReadAhead(IEnumerable<string> moduleDirectories, IEnumerable<string> excluded, SourceTreeSnapshot snapshot)
    {
        HashSet<string> others = excluded.Select(Path.GetFullPath).ToHashSet(PathComparer);
        var headers = new ConcurrentBag<string>();
        ParallelReads.Walk(moduleDirectories.Select(Path.GetFullPath).Distinct(PathComparer), directory =>
        {
            SourceDirectory? listing = null;
            Attempt(() => listing = snapshot.Directory(directory));
            if (listing is null)
            {
                return [];
            }

            foreach (string file in listing.Files.Where(file => file.EndsWith(HeaderExtension, StringComparison.Ordinal)))
            {
                headers.Add(Path.GetFullPath(Path.Join(directory, file)));
            }

            return [.. listing.Directories.Where(child => !child.Link && !SkippedFolders.Contains(child.Name))
                .Select(child => Path.GetFullPath(Path.Join(directory, child.Name))).Where(child => !others.Contains(child))];
        });
        string[] paths = [.. headers.Distinct(PathComparer)];
        ParallelReads.For(paths.Length, index => Attempt(() => snapshot.Marks(paths[index], MarksOf)));
    }

    private static void Attempt(Action read)
    {
        try
        {
            read();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // snapshot이 오류도 기억한다. 이 헤더를 쓰는 찾기가 정해진 순서로 같은 오류를 낸다.
        }
    }

    // 표지를 판정하는 코드다. 이 코드가 든 도구를 다시 지으면 기억한 판정을 모두 버린다.
    private static readonly string Recognizer = string.Join('/', new[] { typeof(ReflectionHeaderScan), typeof(CppSourceText) }
        .Select(type => type.Module.ModuleVersionId.ToString("N")));

    // path(헤더 파일)의 표지다. 파일 정체와 판정 코드가 기억한 것과 같으면 열지 않는다(Docs/Design/BuildReuse 9.15절).
    private static HeaderMarks MarksOf(string path) => MarksStamp(path) is FileStamp stamp
        ? Enum.Parse<HeaderMarks>(FileHashCache.HeaderMarks.Get(path, stamp, static file => ReadMarks(file).ToString("D"), MarksStamp))
        : ReadMarks(path);

    // 표지의 정체다. 입력 해시의 정체에 바뀐 시각(NTFS의 ChangeTime)을 더한다. 덮어써 복사하거나 수정 시각을 되돌리면 크기·수정 시각·파일 ID가 그대로일 수
    // 있지만 바뀐 시각은 달라진다. 방금 쓴 파일인지도 이것으로 본다. 이 값을 믿을 수 없으면 null이라 늘 읽는다: 파일을 이름으로 묻지 못하는 호스트,
    // 링크, 네트워크 드라이브(서버가 지어낸 값일 수 있다), 바뀐 시각이 없는 파일 시스템(FAT).
    private static FileStamp? MarksStamp(string path)
    {
        if (!PathProbe.TryStat(path, out PathStat stat) || ((FileAttributes)stat.FileAttributes & (FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0 ||
            (stat.DeviceCharacteristics & RemoteDevice) != 0 || stat.ChangeTime <= 0 || stat.FileId == 0 || stat.VolumeSerialNumber == 0)
        {
            return null;
        }

        return new(stat.EndOfFile, stat.ChangeTime, FormattableString.Invariant($"{stat.VolumeSerialNumber:x}:{stat.FileId:x}/{stat.LastWriteTime:x}/{Recognizer}"));
    }

    // FILE_REMOTE_DEVICE(ntifs.h)다.
    private const uint RemoteDevice = 0x10;

    // path(헤더 파일)의 표지를 읽는다. 파일을 byte로 한 번 읽어 두 종류를 함께 판정한다. 표지 낱말(ROCKS_ + 꼬리)이 없으면 문자열로 바꾸지 않는다 —
    // 대부분의 헤더가 여기서 끝난다(no-op 빌드가 모든 헤더를 훑는다, Docs/Design/BuildReuse 9.2절). 낱말이 있으면
    // File.ReadAllText와 같은 해석(UTF-8, BOM 감지)으로 원문을 만들어 text 판정(textMarked)을 부른다. UTF-16·UTF-32 BOM 파일은 byte로
    // 거르지 않는다.
    private static HeaderMarks ReadMarks(string path) => MarksIn(File.ReadAllBytes(path));

    private static HeaderMarks MarksIn(byte[] bytes)
    {
        ReadOnlySpan<byte> head = bytes;
        bool wide = head.StartsWith((ReadOnlySpan<byte>)[0xFF, 0xFE]) || head.StartsWith((ReadOnlySpan<byte>)[0xFE, 0xFF]) ||
            head.StartsWith((ReadOnlySpan<byte>)[0x00, 0x00, 0xFE, 0xFF]);
        bool reflection = wide || ContainsWord(bytes, MarkupTails);
        bool shaderParameters = wide || ContainsWord(bytes, ShaderParameterTails);
        if (!reflection && !shaderParameters)
        {
            return HeaderMarks.None;
        }

        using var reader = new StreamReader(new MemoryStream(bytes), System.Text.Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
        string text = reader.ReadToEnd();
        return (reflection && HasMarkup(text) ? HeaderMarks.Reflection : HeaderMarks.None) |
            (shaderParameters && HasShaderParameterMarkup(text) ? HeaderMarks.ShaderParameters : HeaderMarks.None);
    }

    // bytes에 ROCKS_ 뒤로 tails의 하나가 이어지는 자리가 있는가다.
    private static bool ContainsWord(ReadOnlySpan<byte> bytes, string[] tails)
    {
        ReadOnlySpan<byte> prefix = "ROCKS_"u8;
        for (int found = bytes.IndexOf(prefix); found >= 0;)
        {
            ReadOnlySpan<byte> after = bytes[(found + prefix.Length)..];
            foreach (string tail in tails)
            {
                if (after.Length >= tail.Length && IsAscii(after[..tail.Length], tail))
                {
                    return true;
                }
            }

            bytes = after;
            found = bytes.IndexOf(prefix);
        }

        return false;
    }

    private static bool IsAscii(ReadOnlySpan<byte> bytes, string text)
    {
        for (int index = 0; index < text.Length; ++index)
        {
            if (bytes[index] != text[index])
            {
                return false;
            }
        }

        return true;
    }

    // directory 아래의 .h 파일이다(절대 경로). skipped 디렉터리, SkippedFolders 이름의 폴더, 디렉터리 링크에는 들어가지 않는다.
    private static IEnumerable<string> Headers(string directory, string[] skipped, SourceTreeSnapshot snapshot)
    {
        var pending = new Stack<string>([directory]);
        while (pending.Count != 0)
        {
            string current = pending.Pop();
            // 목록을 읽은 뒤 사라진 하위 디렉터리에는 헤더가 없다.
            if (snapshot.Directory(current) is not SourceDirectory listing)
            {
                continue;
            }

            foreach (string file in listing.Files)
            {
                if (file.EndsWith(HeaderExtension, StringComparison.Ordinal))
                {
                    yield return Path.GetFullPath(Path.Join(current, file));
                }
            }

            foreach (SourceSubdirectory child in listing.Directories)
            {
                string full = Path.GetFullPath(Path.Join(current, child.Name));
                // 디렉터리 링크(symlink·junction)에는 들어가지 않는다 — 같은 헤더를 두 경로로 찾거나 순환하지 않게.
                if (!child.Link && !SkippedFolders.Contains(child.Name) && !skipped.Any(skip => IsInside(full, skip)))
                {
                    pending.Push(full);
                }
            }
        }
    }

    // path가 directory 자신이거나 그 아래인가다.
    private static bool IsInside(string path, string directory)
    {
        string prefix = directory.EndsWith(Path.DirectorySeparatorChar) ? directory : directory + Path.DirectorySeparatorChar;
        return path.Equals(directory, PathComparison) || path.StartsWith(prefix, PathComparison);
    }

    // 전처리 지시문 줄(공백 뒤 #으로 시작하는 줄과 역슬래시로 이어진 다음 줄들)을 공백으로 바꾼다. 줄바꿈은 남긴다. 주석·리터럴을 지운
    // 텍스트에 쓴다(여러 줄 #define의 이어진 줄이 표지로 시작해도 표지가 아니다).
    private static string WithoutPreprocessorLines(string text)
    {
        char[] buffer = text.ToCharArray();
        bool continued = false;
        for (int start = 0; start <= text.Length;)
        {
            int newline = text.IndexOf('\n', start);
            int end = newline < 0 ? text.Length : newline;
            ReadOnlySpan<char> line = text.AsSpan(start, end - start);
            ReadOnlySpan<char> leading = line.TrimStart(" \t");
            bool directive = continued || (leading.Length != 0 && leading[0] == '#');
            ReadOnlySpan<char> trailing = line.TrimEnd("\r \t");
            continued = directive && trailing.Length != 0 && trailing[^1] == '\\';
            if (directive)
            {
                buffer.AsSpan(start, end - start).Fill(' ');
            }

            if (newline < 0)
            {
                break;
            }

            start = newline + 1;
        }

        return new string(buffer);
    }
}
