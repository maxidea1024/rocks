using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 이미 지은 Monolithic 타깃의 object에서, Modular로 지으면 링크되지 않을 심볼을 찾는다(Docs/Design/BuildTargets 3.8절 BS8d9). 한 모듈의
/// object가 쓰고 다른 모듈의 object가 정의하는 심볼의 선언에 모듈 API 매크로가 없으면 위반이다. 매크로는 Monolithic에서 빈 값이라 object에 남지
/// 않으므로 헤더의 원문에서 읽는다.
/// </summary>
public static class ModularExportCheck
{
    private const string Rule = "modular-export";
    private const string EngineNamespace = "rocks";

    /// <summary>검사 결과다.</summary>
    /// <param name="Objects">읽은 object의 수.</param>
    /// <param name="Crossing">모듈의 경계를 넘는 심볼의 수.</param>
    /// <param name="Failures">매크로가 없는 선언.</param>
    /// <param name="Notes">위반으로 정하지 못한 것을 알리는 글.</param>
    public sealed record Result(int Objects, int Crossing, IReadOnlyList<CheckFailure> Failures, IReadOnlyList<string> Notes);

    private sealed record ObjectFile(string Module, string Path, string Source);

    // 심볼을 정의하지 않고 쓰는 모듈과, 그 가운데 경로가 가장 앞선 object다.
    private sealed record Use(string Symbol, Dictionary<string, ObjectFile> Users);

    /// <summary>검사하고 결과를 쓴다. 위반이 없으면 0, 있으면 1이다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="compileCommands">빌드 출력의 <c>compile_commands.json</c>.</param>
    /// <param name="jobs">함께 읽을 파일의 수.</param>
    /// <param name="output">요약과 알림을 쓸 곳.</param>
    /// <param name="error">위반을 쓸 곳.</param>
    public static int Run(string root, string compileCommands, int jobs, TextWriter output, TextWriter error)
    {
        var watch = Stopwatch.StartNew();
        Result result = Verify(root, compileCommands, jobs);
        foreach (string note in result.Notes)
        {
            output.WriteLine("note: " + note);
        }

        foreach (CheckFailure failure in result.Failures)
        {
            error.WriteLine(failure);
        }

        output.WriteLine($"modular-exports: {result.Failures.Count} missing export(s); {result.Crossing} symbols cross modules in {result.Objects} objects " +
            $"({watch.Elapsed.TotalSeconds:F0} s)");
        return result.Failures.Count == 0 ? 0 : 1;
    }

    /// <summary>compile DB의 object와 저장소의 헤더를 읽어 export 누락을 찾는다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="compileCommands">빌드 출력의 <c>compile_commands.json</c>. 같은 폴더의 <c>Generated</c>에서 생성 헤더를 읽는다.</param>
    /// <param name="jobs">함께 읽을 파일의 수.</param>
    /// <exception cref="InvalidDataException">object가 없거나(빌드가 끝나지 않았다) COFF가 아니다.</exception>
    public static Result Verify(string root, string compileCommands, int jobs)
    {
        root = Path.GetFullPath(root);
        string build = Path.GetDirectoryName(Path.GetFullPath(compileCommands))!;
        var parallel = new ParallelOptions { MaxDegreeOfParallelism = jobs };
        IReadOnlyList<ObjectFile> objects = ReadObjects(compileCommands, build);
        string[] missing = [.. objects.Select(item => item.Path).Where(path => !File.Exists(path))];
        if (objects.Count == 0 || missing.Length != 0)
        {
            throw new InvalidDataException(objects.Count == 0
                ? compileCommands + " names no object files"
                : $"{missing.Length} of {objects.Count} object files are missing (first: {missing[0]}); build the target first");
        }

        Dictionary<ulong, Use> uses = FindUses(objects, parallel);
        Dictionary<ulong, HashSet<string>> definitions = FindDefinitions(objects, uses, parallel);
        // 심볼마다 (쓰는 object, 정의하는 모듈)이다. 쓰는 모듈에도 정의가 있으면 경계를 넘지 않는다.
        var crossing = new List<(string Symbol, ObjectFile User, string Owner)>();
        foreach ((ulong hash, Use use) in uses)
        {
            if (!definitions.TryGetValue(hash, out HashSet<string>? owners))
            {
                continue;
            }

            ObjectFile? user = use.Users.Values.Where(item => !owners.Contains(item.Module)).MinBy(item => item.Path, StringComparer.Ordinal);
            if (user is not null)
            {
                crossing.Add((use.Symbol, user, owners.Min(StringComparer.Ordinal)!));
            }
        }

        return Judge(root, crossing, objects.Count, ReadHeaders(root, build, parallel));
    }

    private static Result Judge(string root, List<(string Symbol, ObjectFile User, string Owner)> crossing, int objects,
        IReadOnlyList<(string Path, HeaderDeclaration Declaration)> headers)
    {
        HashSet<string> exportedTypes = [.. headers.Where(item => item.Declaration is { IsType: true, Exported: true }).Select(item => item.Declaration.Name)];
        ILookup<string, (string Path, HeaderDeclaration Declaration)> members =
            headers.Where(item => !item.Declaration.IsType).ToLookup(item => item.Declaration.Name, StringComparer.Ordinal);
        var failures = new Dictionary<string, CheckFailure>(StringComparer.Ordinal);
        var notes = new SortedSet<string>(StringComparer.Ordinal);
        var unknown = new SortedSet<string>(StringComparer.Ordinal);
        foreach ((string symbol, ObjectFile user, string owner) in crossing.OrderBy(item => item.Symbol, StringComparer.Ordinal))
        {
            if (CoffSymbols.Member(symbol) is not (string scope, string name) || scope.Split("::")[0] != EngineNamespace || exportedTypes.Contains(scope))
            {
                continue;
            }

            string member = scope + "::" + name;
            var declared = members[member].OrderBy(item => item.Path, StringComparer.Ordinal).ThenBy(item => item.Declaration.Line).ToArray();
            var hidden = declared.Where(item => !item.Declaration.Exported).ToArray();
            string source = Relative(root, user.Source);
            if (declared.Length == 0)
            {
                unknown.Add(member);
            }
            else if (hidden.Length == declared.Length)
            {
                // 오버로드 여럿이 걸려도 고칠 자리는 같다.
                string macro = $"ROCKS_{owner.ToUpperInvariant()}_API";
                failures.TryAdd(member, new(Relative(root, hidden[0].Path), hidden[0].Declaration.Line, Rule,
                    $"{member} is defined in module {owner} and used by module {user.Module} ({source}), but its declaration has no {macro}; " +
                    "a Modular build cannot link it"));
            }
            else if (hidden.Length != 0)
            {
                notes.Add($"only some declarations of {member} are exported ({Relative(root, hidden[0].Path)}:{hidden[0].Declaration.Line} is not); used by {source}");
            }
        }

        if (unknown.Count != 0)
        {
            notes.Add($"no header declares {unknown.Count} symbol(s) that cross modules: {string.Join(", ", unknown.Take(5))}{(unknown.Count > 5 ? ", ..." : "")}");
        }

        return new(objects, crossing.Count,
            [.. failures.Values.OrderBy(failure => failure.Path, StringComparer.Ordinal).ThenBy(failure => failure.Line)], [.. notes]);
    }

    // compile DB의 object다. 유니티 묶음은 소스 여럿이 한 object를 가리킬 수 있다.
    private static IReadOnlyList<ObjectFile> ReadObjects(string compileCommands, string build)
    {
        string folder = Path.Combine(build, "obj") + Path.DirectorySeparatorChar;
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        var objects = new Dictionary<string, ObjectFile>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        foreach ((string directory, string file, string output) in ReadCommands(File.ReadAllBytes(compileCommands)))
        {
            string path = Path.GetFullPath(output, directory);
            // obj 밖은 PCH처럼 모듈의 object가 아닌 산출물이다.
            if (path.StartsWith(folder, comparison) && path.IndexOf(Path.DirectorySeparatorChar, folder.Length) is int end and > 0)
            {
                objects.TryAdd(path, new(path[folder.Length..end], path, Path.GetFullPath(file, directory)));
            }
        }

        return [.. objects.Values];
    }

    // 큰 타깃의 compile DB는 수백 MB이고 거의 다 컴파일 인자다. 필요한 세 값만 읽는다.
    private static List<(string Directory, string File, string Output)> ReadCommands(byte[] bytes)
    {
        ReadOnlySpan<byte> json = bytes;
        ReadOnlySpan<byte> mark = [0xEF, 0xBB, 0xBF];
        var reader = new Utf8JsonReader(json.StartsWith(mark) ? json[mark.Length..] : json);
        var commands = new List<(string, string, string)>();
        string directory = "";
        string file = "";
        string output = "";
        while (reader.Read())
        {
            if (reader.TokenType == JsonTokenType.EndObject)
            {
                if (directory.Length == 0 || file.Length == 0 || output.Length == 0)
                {
                    throw new InvalidDataException("A compile_commands.json entry has no directory, file or output");
                }

                commands.Add((directory, file, output));
                directory = file = output = "";
            }
            else if (reader.TokenType == JsonTokenType.PropertyName)
            {
                string name = reader.GetString()!;
                reader.Read();
                switch (name)
                {
                    case "directory":
                        directory = reader.GetString()!;
                        break;
                    case "file":
                        file = reader.GetString()!;
                        break;
                    case "output":
                        output = reader.GetString()!;
                        break;
                    default:
                        reader.Skip();
                        break;
                }
            }
        }

        return commands;
    }

    private static Dictionary<ulong, Use> FindUses(IReadOnlyList<ObjectFile> objects, ParallelOptions parallel)
    {
        var uses = new Dictionary<ulong, Use>();
        Parallel.ForEach(objects, parallel, item =>
        {
            var used = new Dictionary<ulong, string>();
            CoffSymbols.Read(item.Path, (name, defined) =>
            {
                // 엔진의 C++ 이름만 본다. 외부 라이브러리와 CRT는 Modular에서도 같은 방식으로 링크한다.
                if (!defined && name.Length > 1 && name[0] == (byte)'?' && name.IndexOf("@rocks@@"u8) > 0)
                {
                    used.TryAdd(CoffSymbols.Hash(name), CoffSymbols.Text(name));
                }
            });
            lock (uses)
            {
                foreach ((ulong hash, string symbol) in used)
                {
                    if (!uses.TryGetValue(hash, out Use? use))
                    {
                        uses.Add(hash, use = new(symbol, new(StringComparer.Ordinal)));
                    }

                    if (!use.Users.TryGetValue(item.Module, out ObjectFile? first) || string.CompareOrdinal(item.Path, first.Path) < 0)
                    {
                        use.Users[item.Module] = item;
                    }
                }
            }
        });
        return uses;
    }

    // uses의 심볼을 정의하는 모듈이다.
    private static Dictionary<ulong, HashSet<string>> FindDefinitions(IReadOnlyList<ObjectFile> objects, Dictionary<ulong, Use> uses, ParallelOptions parallel)
    {
        var definitions = new Dictionary<ulong, HashSet<string>>();
        Parallel.ForEach(objects, parallel, item =>
        {
            var found = new List<ulong>();
            CoffSymbols.Read(item.Path, (name, defined) =>
            {
                if (defined && name.Length > 1 && name[0] == (byte)'?')
                {
                    ulong hash = CoffSymbols.Hash(name);
                    if (uses.ContainsKey(hash))
                    {
                        found.Add(hash);
                    }
                }
            });
            lock (definitions)
            {
                foreach (ulong hash in found)
                {
                    if (!definitions.TryGetValue(hash, out HashSet<string>? owners))
                    {
                        definitions.Add(hash, owners = new(StringComparer.Ordinal));
                    }

                    owners.Add(item.Module);
                }
            }
        });
        return definitions;
    }

    // 저장소와 이 타깃의 생성 헤더에서 엔진 네임스페이스의 선언을 모은다.
    private static IReadOnlyList<(string Path, HeaderDeclaration Declaration)> ReadHeaders(string root, string build, ParallelOptions parallel)
    {
        string generated = Path.Combine(build, "Generated");
        IEnumerable<string> files = PolicyChecks.OwnedFiles(root);
        if (Directory.Exists(generated))
        {
            files = files.Concat(Directory.EnumerateFiles(generated, "*.h", SearchOption.AllDirectories));
        }

        var found = new ConcurrentBag<(string, HeaderDeclaration)>();
        Parallel.ForEach(files.Where(path => Path.GetExtension(path) is ".h" or ".inl"), parallel, path =>
        {
            foreach (HeaderDeclaration declaration in HeaderDeclarations.Read(File.ReadAllText(path, Encoding.UTF8)))
            {
                if (declaration.Name.StartsWith(EngineNamespace + "::", StringComparison.Ordinal))
                {
                    found.Add((path, declaration));
                }
            }
        });
        return [.. found];
    }

    private static string Relative(string root, string path) => Path.GetRelativePath(root, path).Replace('\\', '/');
}
