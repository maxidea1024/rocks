using System.Collections.Concurrent;
using System.Diagnostics;
using System.Runtime.ExceptionServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Build;
using Rocks.Build.Rules;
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
    private const int NotedNames = 20;

    /// <summary>검사 결과다.</summary>
    /// <param name="Objects">읽은 object의 수.</param>
    /// <param name="Crossing">모듈의 경계를 넘는 심볼의 수.</param>
    /// <param name="Failures">매크로가 없는 선언.</param>
    /// <param name="Notes">위반으로 정하지 못한 것을 알리는 글.</param>
    public sealed record Result(int Objects, int Crossing, IReadOnlyList<CheckFailure> Failures, IReadOnlyList<string> Notes);

    private sealed record ObjectFile(string Module, string Path);

    // 심볼과, 그것을 정의하지 않고 쓰는 object들이다.
    private sealed record Use(string Symbol, List<ObjectFile> Users);

    /// <summary>검사하고 결과를 쓴다. 위반이 없으면 0, 있으면 1이다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="build">빌드 출력 폴더.</param>
    /// <param name="rulesAssembly">규칙 어셈블리. Modular 시험 타깃이 빼는 시험 소스를 여기서 안다.</param>
    /// <param name="jobs">함께 읽을 파일의 수.</param>
    /// <param name="output">요약과 알림을 쓸 곳.</param>
    /// <param name="error">위반을 쓸 곳.</param>
    public static int Run(string root, string build, string rulesAssembly, int jobs, TextWriter output, TextWriter error)
    {
        var watch = Stopwatch.StartNew();
        Result result = Verify(root, build, MonolithicSources(root, rulesAssembly), jobs);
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

    /// <summary>마지막 빌드의 object와 저장소의 헤더를 읽어 export 누락을 찾는다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="build">빌드 출력 폴더. object의 목록은 <c>action-report.json</c>, 생성 헤더는 <c>Generated</c>에서 읽는다.</param>
    /// <param name="monolithicSources">Modular에서 컴파일하지 않는 소스의 절대 경로. 이 소스만 쓰는 심볼은 세지 않는다.</param>
    /// <param name="jobs">함께 읽을 파일의 수.</param>
    /// <exception cref="InvalidDataException">마지막 빌드가 성공하지 않았거나, object가 없거나, COFF가 아니다.</exception>
    public static Result Verify(string root, string build, IReadOnlySet<string> monolithicSources, int jobs)
    {
        root = Path.GetFullPath(root);
        build = Path.TrimEndingDirectorySeparator(Path.GetFullPath(build));
        var parallel = new ParallelOptions { MaxDegreeOfParallelism = jobs };
        IReadOnlyList<ObjectFile> objects = ReadObjects(build);
        string[] missing = [.. objects.Select(item => item.Path).Where(path => !File.Exists(path))];
        if (objects.Count == 0 || missing.Length != 0)
        {
            throw new InvalidDataException(objects.Count == 0
                ? build + " has no compiled objects"
                : $"{missing.Length} of {objects.Count} object files are missing (first: {missing[0]}); build the target first");
        }

        Dictionary<ulong, Use> uses = FindUses(objects, parallel);
        Dictionary<ulong, HashSet<string>> definitions = FindDefinitions(objects, uses, parallel);
        // 심볼마다 (쓰는 object들, 정의하는 모듈)이다. 쓰는 모듈에도 정의가 있으면 경계를 넘지 않는다.
        var crossing = new List<(string Symbol, ObjectFile[] Users, string Owner)>();
        foreach ((ulong hash, Use use) in uses)
        {
            if (definitions.TryGetValue(hash, out HashSet<string>? owners) &&
                use.Users.Where(item => !owners.Contains(item.Module)).OrderBy(item => item.Path, StringComparer.Ordinal).ToArray() is { Length: > 0 } users)
            {
                crossing.Add((use.Symbol, users, owners.Min(StringComparer.Ordinal)!));
            }
        }

        return Judge(root, crossing, objects.Count, ReadHeaders(root, build, parallel), new(build, monolithicSources));
    }

    /// <summary>
    /// Modular 타깃이 컴파일하지 않는 실행 파일 소스다. Monolithic 타깃만 쓰는 실행 파일 모듈의 소스에서, Modular 타깃의 실행 파일 모듈에도 있는 것을
    /// 뺀다(전역 상태가 있는 서드파티를 직접 쓰는 시험, 내장 진입 프로그램 등 — BuildTargets 3.8절).
    /// </summary>
    private static IReadOnlySet<string> MonolithicSources(string root, string rulesAssembly)
    {
        if (!File.Exists(rulesAssembly))
        {
            throw new FileNotFoundException($"rules assembly {rulesAssembly} is missing; build Programs/Rocks.Tools.csproj first", rulesAssembly);
        }

        LoadedRuleSet rules = PolicySources.Rules(root, rulesAssembly, NativePlatform.Windows, NativeArchitecture.X64, NativeConfiguration.Debug);
        HashSet<string> modular = [.. rules.Targets.Where(target => target.LinkType == NativeLinkType.Modular).SelectMany(target => target.Modules)];
        ILookup<bool, string> sources = rules.Modules.Where(module => module.Kind == NativeModuleKind.Executable)
            .SelectMany(module => module.Sources.Select(path => (Modular: modular.Contains(module.Name), Path: Path.GetFullPath(path, root))))
            .ToLookup(item => item.Modular, item => item.Path);
        return sources[false].Except(sources[true], StringComparer.OrdinalIgnoreCase).ToHashSet(StringComparer.OrdinalIgnoreCase);
    }

    private static Result Judge(string root, List<(string Symbol, ObjectFile[] Users, string Owner)> crossing, int objects,
        IReadOnlyList<(string Path, HeaderDeclaration Declaration)> headers, UserSources sources)
    {
        HashSet<string> types = [.. headers.Where(item => item.Declaration.IsType).Select(item => item.Declaration.Name)];
        HashSet<string> exportedTypes = [.. headers.Where(item => item.Declaration is { IsType: true, Exported: true }).Select(item => item.Declaration.Name)];
        ILookup<string, (string Path, HeaderDeclaration Declaration)> members =
            headers.Where(item => !item.Declaration.IsType).ToLookup(item => item.Declaration.Name, StringComparer.Ordinal);
        var failures = new Dictionary<string, CheckFailure>(StringComparer.Ordinal);
        var partial = new SortedSet<string>(StringComparer.Ordinal);
        var indirect = new SortedSet<string>(StringComparer.Ordinal);
        var monolithic = new SortedSet<string>(StringComparer.Ordinal);
        var unknown = new SortedSet<string>(StringComparer.Ordinal);
        foreach ((string symbol, ObjectFile[] users, string owner) in crossing.OrderBy(item => item.Symbol, StringComparer.Ordinal))
        {
            if (CoffSymbols.Member(symbol) is not (string scope, string name) || scope.Split("::")[0] != EngineNamespace || exportedTypes.Contains(scope))
            {
                continue;
            }

            string member = scope + "::" + name;
            var declared = members[member].OrderBy(item => item.Path, StringComparer.Ordinal).ThenBy(item => item.Declaration.Line).ToArray();
            var hidden = declared.Where(item => !item.Declaration.Exported).ToArray();
            if (declared.Length == 0)
            {
                unknown.Add(member);
            }
            else if (hidden.Length != 0 && !failures.ContainsKey(member))
            {
                string place = $"{Relative(root, hidden[0].Path)}:{hidden[0].Declaration.Line}";
                (ObjectFile User, string Source)? use = sources.Find(users, Spellings(scope, name, types), [.. declared.Select(item => item.Path)]);
                if (use is null)
                {
                    (sources.AllMixed(users) ? monolithic : indirect).Add($"{member} ({place})");
                }
                else if (hidden.Length != declared.Length)
                {
                    partial.Add($"{member} ({place} is not)");
                }
                else
                {
                    // 오버로드 여럿이 걸려도 고칠 자리는 같다.
                    string macro = $"ROCKS_{owner.ToUpperInvariant()}_API";
                    failures.Add(member, new(Relative(root, hidden[0].Path), hidden[0].Declaration.Line, Rule,
                        $"{member} is defined in module {owner} and used by module {use.Value.User.Module} ({Relative(root, use.Value.Source)}), " +
                        $"but its declaration has no {macro}; a Modular build cannot link it"));
                }
            }
        }

        string[] notes =
        [
            .. Note(partial, "only some overloads are exported"),
            .. Note(indirect, "not exported, and no code names it (an inline function or a vtable of an exported class, or a macro, uses it)"),
            .. Note(monolithic, "not exported, and only objects with Monolithic-only code use it"),
            .. Note(unknown, "no header declares it")
        ];
        return new(objects, crossing.Count,
            [.. failures.Values.OrderBy(failure => failure.Path, StringComparer.Ordinal).ThenBy(failure => failure.Line)], notes);
    }

    // 수가 적으면 이름을 모두 적는다. 전에 없던 이름이 나오면 눈에 띈다.
    private static IEnumerable<string> Note(SortedSet<string> names, string reason) => names.Count == 0
        ? []
        : [$"{names.Count} symbol(s) not judged, {reason}: {string.Join(", ", names.Take(NotedNames))}{(names.Count > NotedNames ? ", ..." : "")}"];

    // 멤버를 직접 쓰는 소스에 있을 글이다. 생성자, 소멸자, 연산자는 클래스 이름으로 찾는다. 안쪽 클래스의 멤버는 그 클래스의 이름도 있어야 한다.
    private static string[] Spellings(string scope, string name, HashSet<string> types)
    {
        string type = scope[(scope.LastIndexOf(':') + 1)..];
        string member = name == "operator" || name[0] == '~' ? type : name;
        int outer = scope.LastIndexOf("::", StringComparison.Ordinal);
        return types.Contains(scope) && outer > 0 && types.Contains(scope[..outer]) ? [member, type] : [member];
    }

    // object를 만든 글에서 이름을 찾는다. 같은 파일을 여러 번 보므로 읽은 것을 둔다.
    private sealed class UserSources(string build, IReadOnlySet<string> monolithicSources)
    {
        // Sources는 Modular에서도 컴파일하는 소스다. Headers는 소스가 include한 헤더다. IsMixed면 Modular에서 컴파일하지 않는 글이 섞여 있어, 이
        // object가 쓴다는 것만으로는 어느 소스가 쓰는지 모른다.
        private sealed record Input(string[] Sources, string[] Headers, bool IsMixed);

        // Names는 주석, 문자열, 전처리 지시문 밖의 이름이고, Includes는 include한 파일의 이름이다. IsGuarded면 Monolithic에서만 컴파일하는 글이 있다.
        private sealed record FileText(HashSet<string> Names, HashSet<string> Includes, bool IsGuarded);

        private static readonly Regex IncludeLine = new("^[ \\t]*#[ \\t]*include[ \\t]*[<\"]([^>\"]+)", RegexOptions.CultureInvariant | RegexOptions.Multiline,
            RegexLimits.MatchTimeout);

        private readonly Dictionary<string, Input> inputs = new(StringComparer.Ordinal);
        private readonly Dictionary<string, FileText> texts = new(StringComparer.OrdinalIgnoreCase);

        /// <summary>users가 모두 Modular에서 컴파일하지 않는 글이 섞인 object인가다.</summary>
        public bool AllMixed(ObjectFile[] users) => users.All(user => Read(user.Path).IsMixed);

        // names를 모두 적은 첫 파일과 그 object다. 섞인 object에서는 선언한 헤더를 직접 include한 소스만 믿는다.
        public (ObjectFile User, string Source)? Find(ObjectFile[] users, string[] names, string[] declaring)
        {
            string[] includes = [.. declaring.Select(path => Path.GetFileName(path)).Distinct()];
            bool Includes(string path) => includes.Any(header => Text(path).Includes.Contains(header));
            IEnumerable<(ObjectFile User, string Source)> Mentions(bool headers) =>
                from user in users
                let input = Read(user.Path)
                from path in headers ? input.Headers : input.Sources
                where (!input.IsMixed || (!headers && Includes(path))) && !declaring.Contains(path, StringComparer.OrdinalIgnoreCase) &&
                    names.All(Text(path).Names.Contains)
                select (user, path);

            // 헤더는 시험 도우미의 inline 코드가 쓰는 경우다. 선언한 헤더를 직접 include한 파일이 먼저다.
            foreach (bool headers in new[] { false, true })
            {
                (ObjectFile User, string Source)[] found = [.. Mentions(headers)];
                if (found.Length != 0)
                {
                    return found.OrderBy(use => Includes(use.Source) ? 0 : 1).First();
                }
            }

            return null;
        }

        private Input Read(string path)
        {
            if (inputs.TryGetValue(path, out Input? input))
            {
                return input;
            }

            string dependencies = path + ".deps";
            if (!File.Exists(dependencies))
            {
                throw new InvalidDataException(path + " has no dependency record; build the target first");
            }

            // 첫 줄은 형식이고, 다음부터 "<해시> <경로>"다. 유니티 묶음 파일은 include뿐이다.
            string unity = Path.Combine(build, "Unity") + Path.DirectorySeparatorChar;
            string[] files = [.. File.ReadLines(dependencies).Skip(1).Select(line => Path.GetFullPath(line[(line.IndexOf(' ') + 1)..]))
                .Where(file => !file.StartsWith(unity, StringComparison.OrdinalIgnoreCase) && File.Exists(file))];
            string[] all = [.. files.Where(file => Path.GetExtension(file) is ".cpp" or ".cc" or ".mm")];
            string[] sources = [.. all.Where(file => !monolithicSources.Contains(file))];
            input = new(sources, [.. files.Where(file => Path.GetExtension(file) is ".h" or ".inl")], sources.Length != all.Length || sources.Any(file => Text(file).IsGuarded));
            inputs.Add(path, input);
            return input;
        }

        private FileText Text(string path)
        {
            if (!texts.TryGetValue(path, out FileText? text))
            {
                string whole = File.ReadAllText(path, Encoding.UTF8);
                string kept = WithoutMonolithicCode(whole);
                texts.Add(path, text = new(HeaderDeclarations.Names(kept),
                    [.. IncludeLine.Matches(kept).Select(match => Path.GetFileName(match.Groups[1].Value))], !ReferenceEquals(whole, kept)));
            }

            return text;
        }
    }

    /// <summary>
    /// <c>#if ROCKS_MONOLITHIC</c>처럼 Modular에서 컴파일하지 않는 갈래의 줄을 비운다. 줄 번호는 그대로다. 다른 조건은 모르므로 두 갈래를 모두
    /// 둔다.
    /// </summary>
    public static string WithoutMonolithicCode(string text)
    {
        if (!text.Contains("ROCKS_MONOLITHIC", StringComparison.Ordinal))
        {
            return text;
        }

        // 열린 #if마다 지금 갈래를 비우는가와, 뒤의 갈래를 비우는가다.
        var open = new Stack<(bool Now, bool Later)>();
        string[] lines = text.Split('\n');
        for (int index = 0; index < lines.Length; ++index)
        {
            string line = lines[index].Trim();
            string directive = line.StartsWith('#') ? line[1..].TrimStart() : "";
            if (directive.StartsWith("if", StringComparison.Ordinal) || directive.StartsWith("el", StringComparison.Ordinal) ||
                directive.StartsWith("endif", StringComparison.Ordinal))
            {
                if (directive.StartsWith("if", StringComparison.Ordinal))
                {
                    string condition = directive[2..].Trim();
                    bool simple = !condition.Contains("||", StringComparison.Ordinal);
                    open.Push((simple && condition.StartsWith("ROCKS_MONOLITHIC", StringComparison.Ordinal), condition == "!ROCKS_MONOLITHIC"));
                }
                else if (directive.StartsWith("el", StringComparison.Ordinal) && open.TryPop(out var branch))
                {
                    open.Push((branch.Later, branch.Later));
                }
                else if (directive.StartsWith("endif", StringComparison.Ordinal))
                {
                    open.TryPop(out _);
                }
            }
            else if (open.Any(branch => branch.Now))
            {
                lines[index] = "";
            }
        }

        return string.Join('\n', lines);
    }

    // 마지막 빌드의 compile action이 만든 object다. native-cache.json에는 이미 지운 옛 object도 남고, compile_commands.json은 소스마다의 논리
    // 명령이라 유니티 묶음의 object가 없다.
    private static IReadOnlyList<ObjectFile> ReadObjects(string build)
    {
        using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(build, "action-report.json")));
        JsonElement report = document.RootElement;
        if (!report.GetProperty("Succeeded").GetBoolean() || report.GetProperty("PlanOnly").GetBoolean())
        {
            throw new InvalidDataException(build + " does not hold a finished build (the last one failed, is running, or only planned); build the target first");
        }

        return [.. report.GetProperty("Actions").EnumerateArray().Where(action => action.GetProperty("Kind").GetString() == "Compile")
            .Select(action => new ObjectFile(action.GetProperty("Module").GetString()!, Path.GetFullPath(action.GetProperty("OutputPath").GetString()!, build)))];
    }

    private static Dictionary<ulong, Use> FindUses(IReadOnlyList<ObjectFile> objects, ParallelOptions parallel)
    {
        var uses = new Dictionary<ulong, Use>();
        ForEach(objects, parallel, item =>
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
                        uses.Add(hash, use = new(symbol, []));
                    }

                    use.Users.Add(item);
                }
            }
        });
        return uses;
    }

    // uses의 심볼을 정의하는 모듈이다.
    private static Dictionary<ulong, HashSet<string>> FindDefinitions(IReadOnlyList<ObjectFile> objects, Dictionary<ulong, Use> uses, ParallelOptions parallel)
    {
        var definitions = new Dictionary<ulong, HashSet<string>>();
        ForEach(objects, parallel, item =>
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
        ForEach(files.Where(path => Path.GetExtension(path) is ".h" or ".inl"), parallel, path =>
        {
            foreach (HeaderDeclaration declaration in HeaderDeclarations.Read(WithoutMonolithicCode(File.ReadAllText(path, Encoding.UTF8))))
            {
                if (declaration.Name.StartsWith(EngineNamespace + "::", StringComparison.Ordinal))
                {
                    found.Add((path, declaration));
                }
            }
        });
        return [.. found];
    }

    // 병렬로 읽다가 난 오류를 묶지 않고 그대로 던진다.
    private static void ForEach<T>(IEnumerable<T> items, ParallelOptions parallel, Action<T> action)
    {
        try
        {
            Parallel.ForEach(items, parallel, action);
        }
        catch (AggregateException error)
        {
            ExceptionDispatchInfo.Throw(error.InnerExceptions[0]);
        }
    }

    private static string Relative(string root, string path) => Path.GetRelativePath(root, path).Replace('\\', '/');
}
