using Rocks.Build.Rules;

namespace Rocks.Build;

/// <summary>
/// 실행 중에 받은 Sparks 소스를 컴파일해 실행하는 기능(source eval)의 타깃 정책이다(Docs/Design/SparksRelease.ko.md 6절).
/// </summary>
public enum ScriptEvalPolicy
{
    /// <summary>어느 구성에도 넣지 않는다.</summary>
    Off,

    /// <summary>Release가 아닌 구성에만 넣는다(기본).</summary>
    DevOnly,

    /// <summary>모든 구성에 넣는다. 출시 실행 파일이 컴파일러를 담는다.</summary>
    On
}

/// <summary>쿠킹 매니페스트 밖의 Sparks 모듈(모드)을 적재하는 기능의 타깃 정책이다(Docs/Design/SparksRelease.ko.md 6·7절).</summary>
public enum ExternalModulesPolicy
{
    /// <summary>어느 구성에도 넣지 않는다.</summary>
    Off,

    /// <summary>Release가 아닌 구성에만 넣고, 거기서는 서명 없는 모듈도 받는다(기본).</summary>
    DevOnly,

    /// <summary>모든 구성에 넣고 서명한 모듈만 받는다(개발 구성도 같다 — 출시할 규칙 그대로 시험한다).</summary>
    Signed,

    /// <summary>모든 구성에 넣고 서명 없는 모듈도 받는다.</summary>
    On
}

/// <summary>한 구성에서 받는 외부 모듈이다. 이름과 값은 C++ <c>rocks::build::ExternalScriptAccess</c>와 같다.</summary>
public enum ExternalScriptAccess { None, Signed, Unsigned }

/// <summary>
/// 타깃의 Sparks 정책 둘과 거기서 정해지는 것이다: 구성별 결과(<see cref="AllowsEval"/>·<see cref="Access"/>), 정책이 뺀 모듈의 도달 검사
/// (<see cref="ValidateReach"/>), 출시 구성의 알림(<see cref="ReleaseNotice"/>). 값은 빌드 정보 TU(<c>build::CurrentScriptPolicy()</c>)로
/// 실행 파일에 들어간다. 매크로로 두지 않는 까닭: 엔진 라이브러리가 정책마다 달라지면 설치 SDK로 빌드하는 게임이 정책을 고를 수 없다. 사용 예:
/// <code>
/// var policies = new ScriptPolicies(target.ScriptEval, target.ExternalModules);
/// policies.ValidateReach(target.Kind, configuration, modules, roots);
/// </code>
/// </summary>
/// <param name="Eval">source eval 정책이다.</param>
/// <param name="ExternalModules">외부 모듈 정책이다.</param>
public sealed record ScriptPolicies(ScriptEvalPolicy Eval = ScriptEvalPolicy.DevOnly, ExternalModulesPolicy ExternalModules = ExternalModulesPolicy.DevOnly)
{
    /// <summary>
    /// 실행 파일 없이 엔진 라이브러리만 짓는 타깃(<c>TargetRules.BuildAllRuntimeModules</c>)인가다. 정책은 실행 파일에 무엇이 들어가는지를 정하므로
    /// 이런 타깃은 <see cref="ValidateReach"/>를 받지 않는다. 그 라이브러리로 짓는 게임이 받는다(Docs/Design/BuildTargets 3.14절 BD54).
    /// </summary>
    public bool LibrariesOnly { get; init; }

    /// <summary>두 정책의 기본(<c>DevOnly</c>)이다. 타깃 규칙 없이 만드는 빌드 요청의 값이다.</summary>
    public static ScriptPolicies Default { get; } = new();

    // 정책이 꺼진 출시 타깃에 닿으면 안 되는 모듈이다. SparksCompiler는 eval만 쓰므로 eval 정책을 따른다.
    private static readonly string[] EvalModules = ["SparksCompiler", "ScriptEval"];

    // eval을 넣을 때 실행 파일에 링크하는 모듈이다. SparksCompiler는 이 모듈의 의존으로 따라온다.
    private const string EvalFeature = "ScriptEval";

    private static readonly string[] ExternalModuleModules = ["ScriptModules"];

    // Sparks 프로그램을 돌리는 실행 파일은 이 모듈에 닿는다.
    private const string ProgramModule = "ScriptGame";

    /// <summary>이 구성의 실행 파일이 source eval을 담는가다.</summary>
    public bool AllowsEval(NativeConfiguration configuration) => Eval switch
    {
        ScriptEvalPolicy.Off => false,
        ScriptEvalPolicy.DevOnly => configuration != NativeConfiguration.Release,
        ScriptEvalPolicy.On => true,
        _ => throw new ArgumentException($"ScriptEval: unsupported value {(int)Eval}.")
    };

    /// <summary>이 구성의 실행 파일이 받는 외부 모듈이다.</summary>
    public ExternalScriptAccess Access(NativeConfiguration configuration) => ExternalModules switch
    {
        ExternalModulesPolicy.Off => ExternalScriptAccess.None,
        ExternalModulesPolicy.DevOnly => configuration == NativeConfiguration.Release ? ExternalScriptAccess.None : ExternalScriptAccess.Unsigned,
        ExternalModulesPolicy.Signed => ExternalScriptAccess.Signed,
        ExternalModulesPolicy.On => ExternalScriptAccess.Unsigned,
        _ => throw new ArgumentException($"ExternalModules: unsupported value {(int)ExternalModules}.")
    };

    /// <summary>
    /// 정책이 넣은 기능의 모듈을 타깃의 주 실행 파일(targetModules[0])에 링크하도록 표시한다. 켠 플러그인 모듈과 같은 방식이다
    /// (<see cref="NativeModuleInput.PluginModules"/>): 실행 파일이 의존하지 않아도 링크되고 모듈 표에 보통 행으로 실린다. Sparks 프로그램을 돌리는
    /// (ScriptGame에 닿는) Game·Client·Server 실행 파일만 바꾼다. 이미 닿는 모듈은 그대로 둔다. 결과의 Linked는 더한 모듈이고, 호출자가 빌드
    /// 근에 더한다. <see cref="ValidateReach"/>보다 먼저 부른다.
    /// </summary>
    /// <exception cref="ArgumentException">정책이 넣은 모듈이 modules에 없다(설치 SDK가 그 모듈 없이 만들어졌다).</exception>
    public (IReadOnlyList<NativeModuleInput> Modules, IReadOnlyList<string> Linked) LinkFeatures(TargetKind target, NativeConfiguration configuration,
        IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> targetModules)
    {
        (string Property, string Value, string Module)[] features =
        [
            .. Access(configuration) == ExternalScriptAccess.None
                ? []
                : ExternalModuleModules.Select(name => ("ExternalModules", ExternalModules.ToString(), name)),
            .. AllowsEval(configuration) ? new[] { ("ScriptEval", Eval.ToString(), EvalFeature) } : []
        ];
        if (target.Type is not (TargetType.Game or TargetType.Client or TargetType.Server) || targetModules.Count == 0 || features.Length == 0)
        {
            return (modules, []);
        }

        string primary = targetModules[0];
        Dictionary<string, string?> from = Reach(modules, [primary]);
        bool runsPrograms = from.ContainsKey(ProgramModule) &&
            modules.Any(module => module.Kind == NativeModuleKind.Executable && string.Equals(module.Name, primary, StringComparison.OrdinalIgnoreCase));
        (string Property, string Value, string Module)[] missing = runsPrograms ? [.. features.Where(feature => !from.ContainsKey(feature.Module))] : [];
        if (missing.Length == 0)
        {
            return (modules, []);
        }

        foreach ((string property, string value, string name) in missing)
        {
            if (!modules.Any(module => string.Equals(module.Name, name, StringComparison.Ordinal)))
            {
                throw new ArgumentException($"{property} = {value} links module {name} into {primary}, but the engine does not have it. " +
                    $"Add {name} to the target the installed SDK was exported from, or set TargetRules.{property} to Off (Docs/Design/SparksRelease.ko.md section 6).");
            }
        }

        string[] linked = [.. missing.Select(feature => feature.Module)];
        return ([.. modules.Select(module => string.Equals(module.Name, primary, StringComparison.OrdinalIgnoreCase)
            ? module with { PluginModules = [.. module.PluginModules, .. linked] }
            : module)], linked);
    }

    /// <summary>
    /// 정책이 뺀 기능의 모듈에 닿는지 검사한다. Game·Client·Server 타깃만 본다 — Editor와 Program(도구·시험)은 스크립트를 컴파일하는 것이 일이라
    /// 컴파일러를 링크한다. roots가 비면 모든 모듈에서 시작한다(<see cref="ModuleTypeRules.ValidateReach"/>와 같다).
    /// </summary>
    /// <exception cref="ArgumentException">뺀 모듈에 닿는다(닿은 경로를 적는다) 또는 정의되지 않은 정책 값이다.</exception>
    public void ValidateReach(TargetKind target, NativeConfiguration configuration, IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> roots)
    {
        // 값 검사는 종류와 무관하게 한다.
        bool eval = AllowsEval(configuration);
        bool external = Access(configuration) != ExternalScriptAccess.None;
        if (LibrariesOnly || target.Type is not (TargetType.Game or TargetType.Client or TargetType.Server))
        {
            return;
        }

        (string Property, string Value, string[] Modules)[] excluded =
        [
            .. eval ? [] : new[] { ("ScriptEval", Eval.ToString(), EvalModules) },
            .. external ? [] : new[] { ("ExternalModules", ExternalModules.ToString(), ExternalModuleModules) }
        ];
        if (excluded.Length == 0)
        {
            return;
        }

        Dictionary<string, string?> from = Reach(modules, roots);
        foreach ((string property, string value, string[] names) in excluded)
        {
            foreach (string name in names.Where(from.ContainsKey))
            {
                throw new ArgumentException($"Module {name} is excluded by {property} = {value} in {configuration} {target.Type} targets, but the build " +
                    $"reaches it: {Chain(name, from)}. Remove the dependency or change TargetRules.{property} (Docs/Design/SparksRelease.ko.md section 6).");
            }
        }
    }

    /// <summary>
    /// Release Game·Client·Server가 쿠킹 매니페스트 밖의 코드를 받게 하는 정책이면 빌드가 출력할 문장(영어)이다. 아니면 null이다. 켠 것은 오류가
    /// 아니지만, 그 타깃의 신뢰 경계와 마켓 규정을 검토한 기록이 있어야 한다(Docs/Design/SparksLanguage 12.6·12.8절).
    /// </summary>
    public string? ReleaseNotice(string targetName, TargetKind target, NativeConfiguration configuration)
    {
        if (configuration != NativeConfiguration.Release || target.Type is not (TargetType.Game or TargetType.Client or TargetType.Server))
        {
            return null;
        }

        List<string> accepted = [];
        if (AllowsEval(configuration))
        {
            accepted.Add("script source at run time (ScriptEval = On)");
        }

        if (Access(configuration) is var access && access != ExternalScriptAccess.None)
        {
            accepted.Add($"{(access == ExternalScriptAccess.Signed ? "signed" : "unsigned")} script modules (ExternalModules = {ExternalModules})");
        }

        return accepted.Count == 0
            ? null
            : $"warning: Release target {targetName} accepts code from outside the signed cook manifest: {string.Join(" and ", accepted)}. " +
              "Record the review of this decision with the target (Docs/Design/SparksRelease.ko.md section 6).";
    }

    // roots에서 닿는 모듈마다 처음 닿은 앞 모듈(root면 null)이다. 관계는 LinkClosure.Reachable과 같다.
    private static Dictionary<string, string?> Reach(IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<string> roots)
    {
        var byName = new Dictionary<string, NativeModuleInput>(StringComparer.OrdinalIgnoreCase);
        foreach (NativeModuleInput module in modules)
        {
            byName.TryAdd(module.Name, module);
        }

        var from = new Dictionary<string, string?>(StringComparer.OrdinalIgnoreCase);
        var pending = new Queue<string>();
        foreach (string root in roots.Count == 0 ? [.. byName.Keys] : roots)
        {
            if (from.TryAdd(root, null))
            {
                pending.Enqueue(root);
            }
        }

        while (pending.TryDequeue(out string? name))
        {
            if (!byName.TryGetValue(name, out NativeModuleInput? module))
            {
                continue;
            }

            foreach (string next in module.AllDependencies.Concat(module.PluginModules).Concat(module.DynamicModules))
            {
                if (from.TryAdd(next, module.Name))
                {
                    pending.Enqueue(next);
                }
            }
        }

        return from;
    }

    private static string Chain(string name, Dictionary<string, string?> from)
    {
        List<string> chain = [name];
        while (from[chain[^1]] is { } previous)
        {
            chain.Add(previous);
        }

        chain.Reverse();
        return string.Join(" -> ", chain);
    }
}
