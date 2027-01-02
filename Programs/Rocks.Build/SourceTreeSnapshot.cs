using System.Collections.Concurrent;
using System.IO.Enumeration;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>디렉터리 하나의 목록이다. Files는 파일 이름, Directories는 하위 디렉터리다(둘 다 바로 아래만, 파일 시스템 순서).</summary>
public sealed record SourceDirectory(IReadOnlyList<string> Files, IReadOnlyList<SourceSubdirectory> Directories)
{
    // 이름 비교는 파일 시스템의 기본 대소문자 규칙(Windows·macOS 무시, 그 밖 구분)을 따른다.
    private static readonly StringComparer FileNameComparer = OperatingSystem.IsWindows() || OperatingSystem.IsMacOS()
        ? StringComparer.OrdinalIgnoreCase
        : StringComparer.Ordinal;

    private readonly Lazy<HashSet<string>> names = new(() => Files.ToHashSet(FileNameComparer));
    private readonly Lazy<HashSet<string>> directoryNames = new(() => Directories.Select(directory => directory.Name).ToHashSet(FileNameComparer));

    /// <summary>바로 아래에 name(파일 이름) 파일이 있는가. 이름 집합은 처음 물을 때 한 번 만든다.</summary>
    public bool HasFile(string name) => names.Value.Contains(name);

    /// <summary>바로 아래에 name 디렉터리가 있는가.</summary>
    public bool HasDirectory(string name) => directoryNames.Value.Contains(name);
}

/// <summary>하위 디렉터리 하나다. Link는 디렉터리 링크(symlink·junction)인가다.</summary>
public sealed record SourceSubdirectory(string Name, bool Link);

/// <summary>
/// 계획이 읽는 소스 트리의 기억이다: 디렉터리 목록과 헤더의 표지 유무를 처음 물을 때 한 번만 읽는다. 읽은 뒤의 변경은 보이지 않으므로
/// 트리가 그대로라고 볼 수 있는 계산 한 번 동안만 쓴다. 배치 계산(<c>MetadataLayout.Apply</c>)은 스스로 하나를 만들고, 타깃과 구성마다
/// 계획하는 IDE 계획(Docs/Design/ProjectFiles.ko.md 8.1절)은 하나를 모든 계획에 넘긴다. 여러 스레드가 함께 써도 된다. 같은 것을 동시에
/// 물으면 하나만 읽고 나머지는 기다린다. 읽기 오류도 기억하므로 같은 물음에는 같은 오류다.
/// 사용 예:
/// <code>
/// var snapshot = new SourceTreeSnapshot();
/// SourceDirectory? listing = snapshot.Directory(directory);   // 없는 디렉터리는 null
/// var found = ReflectionHeaderScan.Discover(module, publicIncludes, privateIncludes, snapshot);
/// </code>
/// </summary>
public sealed class SourceTreeSnapshot
{
    // 이름만 읽는다. 숨은 항목도 넣고 읽을 수 없는 디렉터리는 오류다(Directory.EnumerateFiles의 기본과 같다).
    private static readonly EnumerationOptions Everything = new()
    {
        AttributesToSkip = 0,
        IgnoreInaccessible = false,
        RecurseSubdirectories = false
    };

    private static readonly StringComparer PathComparer =
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    private readonly ConcurrentDictionary<string, Lazy<SourceDirectory?>> directories = new(PathComparer);
    private readonly ConcurrentDictionary<string, Lazy<HeaderMarks>> marks = new(PathComparer);
    private readonly ConcurrentDictionary<string, Lazy<bool>> definesFirst = new(PathComparer);
    private readonly ConcurrentDictionary<string, Lazy<long>> lengths = new(PathComparer);
    private readonly ConcurrentDictionary<(string Directory, string Extension), Lazy<string[]>> filesUnder = new();
    private readonly ConcurrentDictionary<string, Lazy<object>> searches = new(StringComparer.Ordinal);

    /// <summary>directory(절대 경로)의 목록이다. 없는 디렉터리는 null이다.</summary>
    /// <exception cref="IOException">디렉터리를 읽을 수 없다(<see cref="UnauthorizedAccessException"/>도 그대로 나간다).</exception>
    public SourceDirectory? Directory(string directory) =>
        directories.GetOrAdd(directory, static path => new(() => List(path))).Value;

    /// <summary>
    /// starts(절대 경로)와 그 아래 폴더의 목록을 나란히 읽어 둔다. 폴더를 차례로 묻는 계산 앞에 부르면 폴더마다의 기다림이 쌓이지 않는다
    /// (<see cref="ParallelReads"/>). 답은 바뀌지 않는다: 읽어 두지 않은 폴더는 물을 때 읽고, 읽지 못한 폴더는 물을 때 같은 오류를 낸다.
    /// 디렉터리 링크에는 들어가지 않는다.
    /// </summary>
    /// <param name="starts">시작할 폴더. 없는 폴더는 넘어간다.</param>
    /// <param name="enter">폴더의 경로와 목록, 하위 폴더 이름을 받아 그 하위 폴더에 들어갈지 정한다. 여러 스레드에서 불린다.</param>
    public void ReadAhead(IEnumerable<string> starts, Func<string, SourceDirectory, string, bool> enter) => ParallelReads.Walk(starts, directory =>
    {
        SourceDirectory? listing;
        try
        {
            listing = Directory(directory);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return [];
        }

        return listing is null ? [] : [.. listing.Directories.Where(child => !child.Link && enter(directory, listing, child.Name))
            .Select(child => Path.Join(directory, child.Name))];
    });

    /// <summary>
    /// 링크를 푼 경로의 기억이다(<c>MetadataLayout.Canonical</c>이 읽고 쓴다): 풀린 디렉터리와 구성 요소 철자를 이은 경로 → 푼 경로. 값은
    /// 키만으로 정해지므로 여러 스레드가 같은 키를 함께 풀어도 결과가 같다.
    /// </summary>
    public ConcurrentDictionary<string, string> ResolvedPaths { get; } = new(StringComparer.Ordinal);

    /// <summary>path(헤더의 절대 경로)의 표지다. 처음 물을 때 read로 읽는다.</summary>
    internal HeaderMarks Marks(string path, Func<string, HeaderMarks> read) =>
        marks.GetOrAdd(path, static (key, reader) => new(() => reader(key)), read).Value;

    /// <summary>path(C++ 소스의 절대 경로)가 첫 #include 앞에서 매크로를 정의하는가(<see cref="UnityBuild.DefinesBeforeFirstInclude"/>).</summary>
    internal bool DefinesBeforeFirstInclude(string path) =>
        definesFirst.GetOrAdd(path, static key => new(() => FileVerdicts.Of(FileHashCache.SourceMarks, key, Recognizer,
            static file => UnityBuild.DefinesBeforeFirstInclude(File.ReadAllText(file)) ? Defines : "") == Defines)).Value;

    private const string Defines = "defines";

    // 위의 판정을 하는 코드다. 이 코드가 든 도구를 다시 지으면 기억한 판정을 모두 버린다.
    private static readonly string Recognizer = FileVerdicts.RecognizerOf(typeof(UnityBuild));

    /// <summary>path(파일의 절대 경로)의 크기다.</summary>
    /// <exception cref="FileNotFoundException">파일이 없다.</exception>
    internal long Length(string path) => lengths.GetOrAdd(path, static key => new(() =>
        PathProbe.TryStat(key, out PathStat stat) && ((FileAttributes)stat.FileAttributes & (FileAttributes.ReparsePoint | FileAttributes.Directory)) == 0
            ? stat.EndOfFile
            : new FileInfo(key).Length)).Value;

    /// <summary>
    /// 계획이 소스마다 차례로 묻는 것을 나란히 읽어 둔다: 모든 sources의 크기와, scanned의 첫 #include 앞의 정의. 답은 바뀌지 않는다 — 읽지 못한
    /// 파일은 물을 때 같은 오류를 낸다.
    /// </summary>
    internal void ReadSources(IReadOnlyList<string> sources, IReadOnlyList<string> scanned) => ParallelReads.For(sources.Count + scanned.Count, index =>
    {
        try
        {
            _ = index < sources.Count ? Length(sources[index]) : DefinesBeforeFirstInclude(scanned[index - sources.Count]) ? 1 : 0;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
    });

    /// <summary>
    /// directory(절대 경로)와 그 아래 모든 디렉터리에서 이름이 extension으로 끝나는 파일의 절대 경로다. 범위와 철자는
    /// <c>Directory.GetFiles(directory, "*" + extension, SearchOption.AllDirectories)</c>와 같고(디렉터리 링크에도 들어간다) 순서는 ordinal이다.
    /// 같은 물음에는 처음 만든 목록을 돌려준다.
    /// </summary>
    /// <exception cref="DirectoryNotFoundException">directory가 없다.</exception>
    public IReadOnlyList<string> FilesUnder(string directory, string extension) => filesUnder.GetOrAdd((directory, extension),
        static (key, tree) => new(() => [.. tree.Walk(key.Directory, key.Extension).Order(StringComparer.Ordinal)]), this).Value;

    /// <summary>
    /// 이 트리만 보고 정해지는 헤더 찾기의 결과를 기억한다. 계획마다 같은 모듈을 다시 훑지 않는다. inputs는 찾기의 종류와 모든 입력이다 —
    /// 결과를 바꾸는 값이 빠지면 다른 찾기의 결과를 받는다. 결과는 여러 계획이 함께 쓰므로 바꾸지 않는다.
    /// </summary>
    internal IReadOnlyList<T> Search<T>(IEnumerable<string> inputs, Func<IReadOnlyList<T>> search) =>
        (IReadOnlyList<T>)searches.GetOrAdd(string.Join('\n', inputs), static (_, run) => new(() => run()), search).Value;

    private IEnumerable<string> Walk(string directory, string extension)
    {
        // 확장자 비교는 파일 시스템의 기본 대소문자 규칙을 따른다(Directory.GetFiles와 같다).
        StringComparison comparison = OperatingSystem.IsWindows() || OperatingSystem.IsMacOS() ? StringComparison.OrdinalIgnoreCase
            : StringComparison.Ordinal;
        if (Directory(directory) is null)
        {
            throw new DirectoryNotFoundException($"Could not find a part of the path '{directory}'.");
        }

        var pending = new Stack<string>([directory]);
        while (pending.TryPop(out string? current))
        {
            // 목록을 읽은 뒤 사라진 하위 디렉터리에는 파일이 없다.
            if (Directory(current) is not SourceDirectory listing)
            {
                continue;
            }

            foreach (string file in listing.Files)
            {
                if (file.EndsWith(extension, comparison))
                {
                    yield return Path.Join(current, file);
                }
            }

            foreach (SourceSubdirectory child in listing.Directories)
            {
                pending.Push(Path.Join(current, child.Name));
            }
        }
    }

    private static SourceDirectory? List(string directory)
    {
        if (!PathProbe.IsDirectory(directory))
        {
            return null;
        }

        var files = new List<string>();
        var directories = new List<SourceSubdirectory>();
        var entries = new FileSystemEnumerable<(string Name, bool Directory, bool Link)>(directory,
            static (ref FileSystemEntry entry) => (entry.FileName.ToString(), entry.IsDirectory, (entry.Attributes & FileAttributes.ReparsePoint) != 0),
            Everything);
        foreach ((string name, bool isDirectory, bool link) in entries)
        {
            if (isDirectory)
            {
                directories.Add(new(name, link));
            }
            else
            {
                files.Add(name);
            }
        }

        return new(files, directories);
    }
}

/// <summary>헤더 파일 하나에 있는 표지의 종류다(<see cref="ReflectionHeaderScan"/>).</summary>
[Flags]
internal enum HeaderMarks
{
    None = 0,

    /// <summary>리플렉션 선언(<c>ROCKS_CLASS</c> 등)이다.</summary>
    Reflection = 1,

    /// <summary>셰이더 파라미터 구조체(<c>ROCKS_SHADER_PARAMETERS</c>)다.</summary>
    ShaderParameters = 2
}
