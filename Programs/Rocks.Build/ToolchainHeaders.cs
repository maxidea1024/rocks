using System.IO.Enumeration;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 툴체인 헤더의 이름이다(keyed 환경 <c>INCLUDE</c>의 디렉터리와 <see cref="NativeToolchain.OwnedRoots"/> 아래). 저장소의 include 디렉터리는
/// 툴체인보다 먼저 찾으므로, 거기에 같은 철자의 파일이 생기면 툴체인 헤더를 가린다(새 <c>Time.h</c>가 <c>&lt;time.h&gt;</c>를 가린다 —
/// Docs/Design/BuildReuse 10.3절). 실제 include 디렉터리가 어느 깊이인지 묻지 않고 경로의 모든 끝부분을 철자로 본다. 사용 예:
/// <code>
/// ToolchainHeaders headers = ToolchainHeaders.Of(toolchain);
/// bool hides = headers.HasFile("time.h");
/// foreach (string spelling in headers.Under("sys")) { /* sys/types.h … */ }
/// </code>
/// </summary>
internal sealed class ToolchainHeaders
{
    private const string FrameworkExtension = ".framework";

    private readonly HashSet<string> files = new(IncludeInventory.Names);

    // 첫 폴더 이름 → 그 이름으로 시작하는 철자(구분자는 호스트의 것)다.
    private readonly Dictionary<string, HashSet<string>> nested = new(IncludeInventory.Names);

    public static ToolchainHeaders Of(NativeToolchain toolchain)
    {
        var headers = new ToolchainHeaders();
        string[] listed = [.. Fingerprints.KeyedEnvironment(toolchain).Where(pair => pair.Key == "INCLUDE" && pair.Value is not null)
            .SelectMany(pair => pair.Value!.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))];
        foreach (string directory in listed.Where(PathProbe.IsDirectory).Distinct(IncludeInventory.Names))
        {
            foreach (string file in Files(directory))
            {
                headers.Add(Path.GetRelativePath(directory, file).Split(Path.DirectorySeparatorChar));
            }
        }

        // 소유 루트(clang resource 디렉터리, SDK sysroot, NDK)에는 라이브러리와 도구도 있다. include 폴더 아래만 헤더다.
        foreach (string root in toolchain.OwnedRoots.Values.Where(PathProbe.IsDirectory).Distinct(IncludeInventory.Names))
        {
            foreach (string file in Files(root))
            {
                string[] parts = Path.GetRelativePath(root, file).Split(Path.DirectorySeparatorChar);
                int include = Array.IndexOf(parts, "include", 0, parts.Length - 1);
                if (include >= 0 || Path.GetFileName(root) == "include")
                {
                    headers.Add(parts[(include + 1)..]);
                }

                // <X/Y.h>는 X.framework/Headers/Y.h다.
                int bundle = Array.FindLastIndex(parts, part => part.EndsWith(FrameworkExtension, StringComparison.Ordinal));
                int inside = bundle < 0 ? -1 : Array.IndexOf(parts, "Headers", bundle, parts.Length - 1 - bundle);
                if (inside >= 0)
                {
                    headers.Add([parts[bundle][..^FrameworkExtension.Length], .. parts[(inside + 1)..]]);
                }
            }
        }

        return headers;
    }

    /// <summary>폴더 없이 적을 수 있는 툴체인 헤더 이름인가다.</summary>
    public bool HasFile(string name) => files.Contains(name);

    /// <summary>첫 폴더가 <paramref name="directory"/>인 툴체인 헤더 철자다.</summary>
    public IReadOnlyCollection<string> Under(string directory) => nested.TryGetValue(directory, out HashSet<string>? found) ? found : [];

    private void Add(string[] parts)
    {
        files.Add(parts[^1]);
        for (int first = parts.Length - 2; first >= 0; --first)
        {
            if (!nested.TryGetValue(parts[first], out HashSet<string>? spellings))
            {
                nested.Add(parts[first], spellings = new(IncludeInventory.Names));
            }

            spellings.Add(string.Join(Path.DirectorySeparatorChar, parts[first..]));
        }
    }

    // 링크로 된 파일(macOS SDK의 ncurses.h)과 폴더도 그 이름으로 찾아진다. framework 안의 폴더 링크(Headers, Versions/Current)만 건너뛴다 — 실제 폴더를
    // 따로 만난다.
    private static IEnumerable<string> Files(string root)
    {
        var options = new EnumerationOptions { AttributesToSkip = 0, IgnoreInaccessible = true };
        var pending = new Stack<string>([root]);
        while (pending.TryPop(out string? directory))
        {
            bool bundle = directory.Contains(FrameworkExtension + Path.DirectorySeparatorChar, StringComparison.Ordinal) ||
                directory.EndsWith(FrameworkExtension, StringComparison.Ordinal);
            foreach ((string path, bool folder, bool link) in new FileSystemEnumerable<(string, bool, bool)>(directory,
                         static (ref FileSystemEntry entry) => (entry.ToFullPath(), entry.IsDirectory, (entry.Attributes & FileAttributes.ReparsePoint) != 0), options))
            {
                if (!folder)
                {
                    yield return path;
                }
                else if (!link || (!bundle && !IncludeInventory.PointsAbove(path)))
                {
                    pending.Push(path);
                }
            }
        }
    }
}
