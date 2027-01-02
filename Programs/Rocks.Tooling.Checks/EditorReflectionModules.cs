using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 리플렉션 타입이 있는 모듈을 에디터가 모두 싣고 시작하는지 보는 정책이다(rule <c>editor-reflection-modules</c>, Docs/Design/BuildTargets 3.3절
/// BD70). 싣지 않은 모듈이 하나라도 있으면 <c>RocksStrata --run=text-sync</c>가 오류로 끝나 아무도 문구 파일을 갱신하지 못하고, 싣기만 하고 시작하지
/// 않은 모듈의 타입과 설정은 에디터에 나오지 않는다. 대상은 <c>&lt;모듈&gt;.rocksids.json</c>에 은퇴하지 않은 타입이 있는 모듈이다. 시험 전용
/// 모듈은 에디터가 싣지 않으므로 뺀다. 사용 예:
/// <c>EditorReflectionModules.Check(root, ReleaseExclusion.DefaultRulesAssembly(root))</c>.
/// </summary>
public static partial class EditorReflectionModules
{
    /// <summary>정책의 rule id다.</summary>
    public const string Rule = "editor-reflection-modules";

    /// <summary>에디터가 이름으로 시작하는 모듈을 적은 소스다.</summary>
    public const string StartedModuleSource = "Programs/RocksStrata/Private/StrataModules.cpp";

    private const string EditorTarget = "RocksStrata";

    private const string ShellModule = "EditorFramework";

    private const string RuntimeList = "StrataRuntimeModules";

    private const string FeatureList = "StrataFeatureModules";

    // 에디터를 짓는 플랫폼이다.
    private static readonly (NativePlatform Platform, NativeArchitecture Architecture)[] Platforms =
        [(NativePlatform.Windows, NativeArchitecture.X64), (NativePlatform.MacOS, NativeArchitecture.Arm64)];

    /// <summary>저장소 규칙을 에디터 플랫폼마다 평가해 검사한다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="rulesAssembly">규칙 어셈블리의 경로.</param>
    /// <returns>빠진 모듈과 플랫폼마다 한 항목.</returns>
    /// <exception cref="FileNotFoundException">규칙 어셈블리가 없다(먼저 <c>dotnet build Programs/Rocks.Tools.csproj</c>).</exception>
    public static IReadOnlyList<CheckFailure> Check(string root, string rulesAssembly)
    {
        root = Path.GetFullPath(root);
        if (!File.Exists(rulesAssembly))
        {
            throw new FileNotFoundException($"rules assembly {rulesAssembly} is missing; build Programs/Rocks.Tools.csproj first", rulesAssembly);
        }

        string source = PolicySources.ReadText(Path.Combine(root, StartedModuleSource));
        List<string> started = [ShellModule];
        foreach (string list in new[] { RuntimeList, FeatureList })
        {
            IReadOnlyList<string> names = ListedModules(source, list);
            if (names.Count == 0)
            {
                return [new(StartedModuleSource, 0, Rule, $"the module list {list} was not found; update EditorReflectionModules when the list moves")];
            }

            started.AddRange(names);
        }

        List<CheckFailure> failures = [];
        foreach ((NativePlatform platform, NativeArchitecture architecture) in Platforms)
        {
            LoadedRuleSet rules = PolicySources.Rules(root, rulesAssembly, platform, architecture, NativeConfiguration.Development);
            if (rules.Targets.FirstOrDefault(target => target.Name == EditorTarget) is not { } editor)
            {
                failures.Add(new($"target {EditorTarget}", 0, Rule, $"target {EditorTarget} is missing ({platform})"));
                continue;
            }

            DescriptorModuleSet plugins;
            try
            {
                plugins = EngineTargetPlugins.Resolve(editor, rules.Modules, rules.Plugins, root, platform, NativeConfiguration.Development);
                plugins.Apply(rules.Modules, editor.Modules);
            }
            catch (DescriptorException error)
            {
                failures.Add(new($"target {EditorTarget}", 0, Rule, $"target {EditorTarget} ({platform}): {error.Message}"));
                continue;
            }

            failures.AddRange(Analyze(rules.Modules, ReflectionModules(root, rules.Modules), editor.Modules, plugins.IncludedPluginModules, started, platform));
        }

        return failures;
    }

    /// <summary>한 플랫폼의 평가 결과를 검사한다. 규칙 평가와 떨어진 함수다(음성 대조 시험이 직접 부른다).</summary>
    /// <param name="modules">평가한 모듈.</param>
    /// <param name="reflected">에디터에 있어야 하는 모듈의 이름.</param>
    /// <param name="executables">에디터 타깃의 모듈.</param>
    /// <param name="plugins">에디터가 싣는 플러그인의 모듈.</param>
    /// <param name="started">에디터가 이름으로 시작하는 모듈.</param>
    /// <param name="platform">규칙을 평가한 플랫폼.</param>
    /// <returns>빠진 모듈마다 한 항목.</returns>
    public static IReadOnlyList<CheckFailure> Analyze(IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> reflected, IReadOnlyList<string> executables,
        IReadOnlyList<string> plugins, IReadOnlyList<string> started, NativePlatform platform)
    {
        Dictionary<string, NativeModuleInput> byName = modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
        HashSet<string> carried = LinkClosure.Reachable([.. executables, .. plugins], byName);
        // 모듈을 시작하면 그 링크 의존도 시작한다. 동적 모듈은 이름으로 시작해야 하므로 따라가지 않는다.
        HashSet<string> running = new(StringComparer.OrdinalIgnoreCase);
        foreach (string name in executables.Concat(plugins).Concat(started).Where(byName.ContainsKey))
        {
            running.Add(name);
            running.UnionWith(LinkClosure.Of(name, byName, withDynamic: false, withPlugins: false));
        }

        List<CheckFailure> failures = [];
        foreach (string name in reflected)
        {
            if (!carried.Contains(name))
            {
                failures.Add(new($"module {name}", 0, Rule, $"module {name} has reflected types but {EditorTarget} does not carry it, so --run=text-sync fails; add it to " +
                    $"DynamicModules in Programs/RocksStrata/RocksStrata.Build.cs and to {RuntimeList} in {StartedModuleSource} ({platform})"));
            }
            else if (!running.Contains(name))
            {
                failures.Add(new($"module {name}", 0, Rule, $"module {name} has reflected types but {EditorTarget} never starts it, so the editor does not know its types and " +
                    $"settings; add it to {RuntimeList} in {StartedModuleSource} ({platform})"));
            }
        }

        return failures;
    }

    /// <summary>C++ 소스에서 <c>constexpr StringView &lt;list&gt;[] = {"A", "B"};</c>에 적힌 이름을 읽는다.</summary>
    /// <param name="source">소스의 글.</param>
    /// <param name="list">배열의 이름.</param>
    /// <returns>적힌 순서의 이름. 배열이 없으면 빈 목록.</returns>
    public static IReadOnlyList<string> ListedModules(string source, string list)
    {
        Match array = Regex.Match(source, $@"\bStringView\s+{Regex.Escape(list)}\[\]\s*=\s*\{{(?<names>[^}}]*)\}}");
        return array.Success ? [.. ModuleName().Matches(array.Groups["names"].Value).Select(match => match.Groups["name"].Value)] : [];
    }

    /// <summary>은퇴하지 않은 리플렉션 타입이 있는 모듈의 이름이다.</summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="modules">평가한 모듈. 시험 전용 모듈과 폴더가 없는 모듈은 보지 않는다.</param>
    /// <returns>모듈 순서의 이름.</returns>
    public static IReadOnlyList<string> ReflectionModules(string root, IReadOnlyList<NativeModuleInput> modules)
    {
        List<string> names = [];
        foreach (NativeModuleInput module in modules.Where(module => !module.TestOnly && module.ModuleDirectory is not null))
        {
            string folder = Path.GetFullPath(module.ModuleDirectory!, root);
            string ids = Path.Combine(folder, Path.GetFileName(folder) + ".rocksids.json");
            if (PolicySources.FileExists(ids) && HasType(ids))
            {
                names.Add(module.Name);
            }
        }

        return names;
    }

    private static bool HasType(string path)
    {
        using JsonDocument document = JsonDocument.Parse(PolicySources.ReadText(path));
        return document.RootElement.GetProperty("entries").EnumerateArray()
            .Any(entry => entry.GetProperty("kind").GetString() == "type" && !entry.GetProperty("retired").GetBoolean());
    }

    [GeneratedRegex("\"(?<name>[A-Za-z0-9_]+)\"")]
    private static partial Regex ModuleName();
}
