using System.Collections.Concurrent;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// include 폴더 목록 하나로 <c>#include</c> 철자를 파일 경로로 푼다(include 사전 검사 — Docs/Design/BuildTargets 3.5절 BS1c). 따옴표 include는
/// 그 파일의 폴더를 먼저 보고, 그다음 폴더 목록을 순서대로 본다. 파일 유무는 <see cref="SourceTreeSnapshot"/>의 목록으로 판정한다. 여러 스레드가
/// 함께 써도 된다.
/// </summary>
internal sealed class IncludeResolver(string[] directories, SourceTreeSnapshot tree)
{
    private readonly ConcurrentDictionary<string, string?> found = new(StringComparer.Ordinal);
    // 철자의 첫 이름 → 그 이름의 폴더나 파일이 있는 include 폴더다(폴더가 수백 개라 철자마다 모두 묻지 않는다).
    private readonly ConcurrentDictionary<string, string[]> candidates = new(StringComparer.Ordinal);

    /// <summary>include를 적은 파일이 <paramref name="from"/>(절대 경로)일 때의 파일 경로다. 폴더 목록에 없으면(툴체인 헤더 등) null이다.</summary>
    public string? Find(IncludeDirective include, string from)
    {
        if (Path.IsPathRooted(include.Spelling))
        {
            return null;
        }

        return (include.Quoted ? Beside(tree, include, from) : null) ?? found.GetOrAdd(include.Spelling, Search);
    }

    /// <summary><paramref name="from"/>(절대 경로)의 폴더 기준으로 푼 경로다. 그 파일이 없으면 null이다.</summary>
    public static string? Beside(SourceTreeSnapshot tree, IncludeDirective include, string from) =>
        In(tree, Path.GetDirectoryName(from)!, include.Spelling);

    private string? Search(string spelling)
    {
        int separator = spelling.AsSpan().IndexOfAny('/', '\\');
        string first = separator < 0 ? spelling : spelling[..separator];
        string[] within = first is "." or ".." ? directories : candidates.GetOrAdd(first, name =>
            [.. directories.Where(directory => Listing(tree, directory) is { } listing && (listing.HasDirectory(name) || listing.HasFile(name)))]);
        foreach (string directory in within)
        {
            if (In(tree, directory, spelling) is string path)
            {
                return path;
            }
        }

        return null;
    }

    private static string? In(SourceTreeSnapshot tree, string directory, string spelling)
    {
        string path = DirectoryPath.Full(Path.Combine(directory, spelling));
        return Path.GetDirectoryName(path) is string parent && Listing(tree, parent) is { } listing && listing.HasFile(Path.GetFileName(path)) ? path : null;
    }

    // 읽을 수 없는 폴더는 없는 폴더처럼 넘어간다(그 폴더의 헤더가 필요하면 컴파일러가 알린다).
    private static SourceDirectory? Listing(SourceTreeSnapshot tree, string directory)
    {
        try
        {
            return tree.Directory(directory);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }
}
