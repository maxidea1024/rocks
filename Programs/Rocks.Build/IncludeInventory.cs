using System.Collections.Concurrent;
using System.Runtime.ExceptionServices;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 빌드 시작 때 include로 찾을 수 있는 파일의 이름 목록이다(정밀 include 검증 — Docs/Design/BuildReuse 10.4절). 내용과 확장자는 보지 않는다.
/// 빌드 하나 동안만 쓰고, 여러 스레드가 함께 물어도 된다. 사용 예:
/// <code>
/// var inventory = new IncludeInventory(headerDirectories, generatedHeaders, outputDirectory);
/// foreach (string path in inventory.Named("Guid.h")) { /* 같은 이름의 파일 모두 */ }
/// bool there = inventory.HasFile(@"C:\src\Public\Core\Guid.h");
/// </code>
/// </summary>
internal sealed class IncludeInventory
{
    /// <summary>파일과 폴더 이름의 비교다(파일 시스템의 기본 규칙 — Windows와 macOS는 대소문자를 무시한다).</summary>
    internal static readonly StringComparer Names = OperatingSystem.IsWindows() || OperatingSystem.IsMacOS()
        ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    private readonly SourceTreeSnapshot tree = new();

    private readonly string output;

    private readonly HashSet<string> produced;

    private readonly ConcurrentDictionary<string, string> digests = new(Names);

    // 훑지 않은 폴더의 목록을 처음 읽은 때다(UTC).
    private readonly ConcurrentDictionary<string, DateTime> readAt = new(Names);

    // 대상이 있는 파일인가다. 대상이 없는 링크는 clang이 건너뛴다.
    private readonly ConcurrentDictionary<string, bool> readable = new(Names);

    private readonly ConcurrentDictionary<string, SourceDirectory?> unindexed = new(Names);

    private readonly HashSet<string> covered = new(Names);

    private readonly Dictionary<string, List<string>> byName = new(Names);

    private readonly Dictionary<string, List<string>>.AlternateLookup<ReadOnlySpan<char>> lookup;

    /// <param name="directories">아래까지 모두 훑을 폴더다(절대 경로).</param>
    /// <param name="produced">이 빌드가 만드는 헤더다. 아직 없어도 있는 것으로 본다.</param>
    /// <param name="output">빌드 출력 폴더다. 그것을 품은 폴더를 훑을 때 뺀다.</param>
    /// <exception cref="IOException">폴더를 읽을 수 없다(<see cref="UnauthorizedAccessException"/>도 그대로 나간다).</exception>
    public IncludeInventory(IEnumerable<string> directories, IEnumerable<string> produced, string output)
    {
        this.output = Trim(output);
        this.produced = produced.Select(Trim).ToHashSet(Names);
        lookup = byName.GetAlternateLookup<ReadOnlySpan<char>>();
        // 한 단계씩 넓혀 가며 폴더 목록을 함께 읽는다(폴더가 수천 개다). 색인은 읽은 뒤 한 스레드가 만든다.
        string[] level = [.. directories.Select(Trim).Where(covered.Add)];
        while (level.Length != 0)
        {
            string[] current = level;
            var children = new string[current.Length][];
            try
            {
                Parallel.For(0, current.Length, index => children[index] = Children(current[index]));
            }
            catch (AggregateException error)
            {
                ExceptionDispatchInfo.Capture(error.InnerExceptions[0]).Throw();
            }

            foreach (string directory in current)
            {
                foreach (string file in List(directory)?.Files ?? [])
                {
                    Index(directory + Path.DirectorySeparatorChar + file);
                }
            }

            level = [.. children.SelectMany(found => found).Where(covered.Add)];
        }

        foreach (string path in this.produced.Where(path => Parent(path) is not string directory || !covered.Contains(directory) || !OnDisk(path)))
        {
            Index(path);
        }
    }

    /// <summary>훑은 폴더 수다.</summary>
    public int DirectoryCount => covered.Count;

    /// <summary>이름이 <paramref name="name"/>인 파일의 경로다. 훑은 폴더의 것만 있다.</summary>
    public IReadOnlyList<string> Named(ReadOnlySpan<char> name) => lookup.TryGetValue(name, out List<string>? paths) ? paths : [];

    /// <summary>
    /// 폴더 바로 아래에서 <see cref="Named"/>에 없는 것이다: 훑지 않은 폴더의 파일과, 하위 폴더 가운데 훑지 않은 것. 그 아래의 파일은
    /// <see cref="HasFile"/>로 물어야 한다. 훑은 폴더이거나 없는 폴더면 null이다.
    /// </summary>
    public SourceDirectory? Unindexed(string directory) => covered.Contains(directory) ? null : unindexed.GetOrAdd(directory, key => Directory(key) is SourceDirectory listing
        ? new(listing.Files, [.. listing.Directories.Where(child => !covered.Contains(key + Path.DirectorySeparatorChar + child.Name))]) : null);

    /// <summary>파일이 있는가다. 훑지 않은 폴더도 처음 물을 때 그 폴더의 목록을 읽어 답한다. 대상이 없는 링크는 없는 것이다.</summary>
    public bool HasFile(string path) => produced.Contains(path) || (OnDisk(path) && readable.GetOrAdd(path, LeadsToFile));

    /// <summary>빌드 출력 폴더이거나 그 아래인가다.</summary>
    public bool IsOutput(string directory) => Fingerprints.IsUnder(directory, output);

    /// <summary>이 빌드가 만드는 헤더인가다.</summary>
    public bool IsProduced(string path) => produced.Contains(path);

    /// <summary>폴더 바로 아래의 목록이다. 없으면 null이다.</summary>
    public SourceDirectory? Directory(string directory)
    {
        SourceDirectory? listing = List(directory);
        if (!covered.Contains(directory) && !readAt.ContainsKey(directory))
        {
            readAt.TryAdd(directory, DateTime.UtcNow);
        }

        return listing;
    }

    /// <summary>
    /// 목록에 있는 이 파일이 <paramref name="moment"/>(UTC)부터 지금까지 그대로 있었는가다. 지금 없거나, 그 뒤에 쓰였거나(지웠다 다시 만든 것일 수 있다),
    /// 훑지 않은 폴더의 것인데 그 폴더를 나중에 처음 읽었으면 거짓이다. null이면 지금 있는지만 본다. 이 빌드가 만드는 헤더는 늘 참이다.
    /// </summary>
    public bool StoodSince(string path, DateTime? moment)
    {
        if (produced.Contains(path))
        {
            return true;
        }

        return PathProbe.IsFile(path) && (moment is not DateTime start || (KnownBefore(Parent(path)!, start) && !Fingerprints.WrittenSince(path, start)));
    }

    /// <summary>
    /// 이미 물어본 이 폴더에 <paramref name="moment"/>(UTC)부터 지금까지 더해지거나 빠진 항목이 없는가다. 훑은 폴더는 엔진의 입력 확인이 따로 본다. 빌드 출력
    /// 폴더에는 빌드가 늘 쓰므로 묻지 않는다.
    /// </summary>
    public bool Settled(string directory, DateTime moment) => IsOutput(directory) || Directory(directory) is null || KnownBefore(directory, moment);

    /// <summary>
    /// 폴더와 그 아래 모든 파일 이름의 해시다. 점으로 시작하는 폴더(<c>.vs</c> 등 — 도구가 늘 고친다)에는 들어가지 않는다. <paramref name="nested"/>가 거짓이면
    /// 바로 아래만 본다.
    /// </summary>
    public string NamesDigest(string directory, bool nested = true) => digests.GetOrAdd((nested ? "" : "*") + directory, _ =>
    {
        var names = new List<string>();
        var visited = new HashSet<string>(Names);
        var pending = new Stack<string>([directory]);
        while (pending.TryPop(out string? current))
        {
            if (!visited.Add(current))
            {
                continue;
            }

            names.AddRange((List(current)?.Files ?? []).Select(file => Path.GetRelativePath(Rooted(directory), current + Path.DirectorySeparatorChar + file)));
            if (nested)
            {
                foreach (string child in Children(current).Where(child => child[child.LastIndexOf(Path.DirectorySeparatorChar) + 1] != '.'))
                {
                    pending.Push(child);
                }
            }
        }

        return Fingerprints.Strings(names.Order(StringComparer.Ordinal));
    });

    /// <summary>끝의 구분자를 뺀 절대 경로다(드라이브 루트도 뺀다). 이 클래스에 넘기는 폴더 철자는 모두 이 모양이다.</summary>
    public static string Trim(string path) => Rocks.Tooling.Common.DirectoryPath.Full(path).TrimEnd(Path.DirectorySeparatorChar);

    // 폴더에 항목이 더해지거나 빠지면 폴더의 수정 시각이 바뀐다. 그대로면 나중에 읽은 목록도 그때의 것이다.
    private bool KnownBefore(string directory, DateTime moment) => covered.Contains(directory) ||
        (readAt.TryGetValue(directory, out DateTime read) && (read < moment || !Fingerprints.WrittenSince(Rooted(directory), moment)));

    private static bool LeadsToFile(string path)
    {
        try
        {
            var file = new FileInfo(path);
            return file.LinkTarget is null || file.ResolveLinkTarget(true)?.Exists == true;
        }
        catch (IOException)
        {
            // 서로를 가리키는 링크다.
            return false;
        }
    }

    /// <summary>
    /// 파일이나 폴더를 품은 폴더다(<see cref="Trim"/>한 모양). 드라이브 루트에는 없으므로 null이다. <see cref="Path.GetDirectoryName(string)"/>은 드라이브 루트를
    /// 구분자가 붙은 다른 모양으로 준다.
    /// </summary>
    public static string? Parent(string path) => path.LastIndexOf(Path.DirectorySeparatorChar) is int end and > 0 ? path[..end] : null;

    // 구분자 없는 드라이브 이름(W:)은 그 드라이브의 현재 폴더를 뜻하므로 루트로 고쳐 읽는다.
    private static string Rooted(string directory) => directory.Length == 0 || directory[^1] == ':' ? directory + Path.DirectorySeparatorChar : directory;

    private SourceDirectory? List(string directory) => tree.Directory(Rooted(directory));

    private bool OnDisk(string path)
    {
        int separator = path.LastIndexOf(Path.DirectorySeparatorChar);
        return separator > 0 && Directory(path[..separator])?.HasFile(path[(separator + 1)..]) == true;
    }

    private void Index(string path)
    {
        ReadOnlySpan<char> name = path.AsSpan(path.LastIndexOf(Path.DirectorySeparatorChar) + 1);
        if (!lookup.TryGetValue(name, out List<string>? paths))
        {
            byName.Add(name.ToString(), paths = []);
        }

        paths.Add(path);
    }

    // 들어갈 하위 폴더다. .git, 중첩 작업 사본(.git을 가진 폴더), 다른 빌드 출력, 이 빌드의 출력에는 들어가지 않는다(폴더 목록 열거
    // Fingerprints.TreeFiles와 같다 — 점으로 시작하는 폴더만 더 들어간다). 이 폴더 자체를 직접 받으면 훑는다.
    private string[] Children(string directory)
    {
        if (List(directory) is not SourceDirectory listing)
        {
            return [];
        }

        var children = new List<string>();
        foreach (SourceSubdirectory child in listing.Directories)
        {
            string path = directory + Path.DirectorySeparatorChar + child.Name;
            if (child.Name == ".git" || Names.Equals(path, output) || (child.Link && PointsAbove(path)))
            {
                continue;
            }

            SourceDirectory? inside = List(path);
            if (inside is null || inside.HasFile(".git") || inside.HasDirectory(".git") || inside.HasFile(".native-build.lock") || inside.HasFile(".rocks-invocation.lock"))
            {
                continue;
            }

            children.Add(path);
        }

        return [.. children];
    }

    /// <summary>
    /// 폴더 링크가 자기를 품은 폴더를 가리키는가다. 들어가면 끝나지 않는다. 링크를 두 번 거쳐 돌아오는 것은 돌아온 자리에서 참이 된다. 링크가 아닌 특수 폴더(클라우드
    /// 동기화 폴더 등)와 끊어진 링크는 거짓이다.
    /// </summary>
    internal static bool PointsAbove(string link)
    {
        try
        {
            if (System.IO.Directory.ResolveLinkTarget(link, true)?.FullName is not string target)
            {
                return false;
            }

            for (string? parent = Path.GetDirectoryName(link); parent is not null; parent = Path.GetDirectoryName(parent))
            {
                if (Names.Equals(Trim(System.IO.Directory.ResolveLinkTarget(parent, true)?.FullName ?? parent), Trim(target)))
                {
                    return true;
                }
            }
        }
        catch (IOException)
        {
            // 서로를 가리키는 링크다. 열 수 없는 폴더라 들어가지도 못한다.
        }

        return false;
    }
}
