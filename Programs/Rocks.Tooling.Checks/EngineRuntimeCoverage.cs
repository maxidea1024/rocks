using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 모든 엔진 런타임 모듈을 게임 구성으로 짓는 타깃이 있는지 보는 정책이다(rule <c>engine-runtime-coverage</c>, Docs/Design/BuildTargets 3.14절 BD54).
/// 에디터 데이터를 끈 구성으로 아무도 짓지 않는 모듈은 게임에서만 나는 컴파일 오류를 숨긴다. 플랫폼(Windows, macOS, Android)과 구성(Development,
/// Release)마다 저장소 규칙을 평가해 다음을 본다.
/// <list type="bullet">
/// <item>설치 SDK로 내보내는 타깃(<see cref="GameTarget"/>, <see cref="ServerTarget"/>)이 종류가 맞는 엔진 런타임 모듈을 모두 짓는다.</item>
/// <item>SDK에서 뺀 모듈(<see cref="NativeModuleInput.SdkExclusionReason"/>)에 싣는 모듈이 의존하지 않는다.</item>
/// <item>SDK에서 뺀 모듈은 에디터 데이터를 끈 다른 타깃이 짓는다.</item>
/// </list>
/// 사용 예: <c>EngineRuntimeCoverage.Check(root, ReleaseExclusion.DefaultRulesAssembly(root))</c>.
/// </summary>
public static class EngineRuntimeCoverage
{
    /// <summary>설치 SDK의 Game 변형으로 내보내는 타깃이다.</summary>
    public const string GameTarget = "Engine";

    /// <summary>설치 SDK의 Server 변형으로 내보내는 타깃이다.</summary>
    public const string ServerTarget = "EngineServer";

    private const string Rule = "engine-runtime-coverage";

    private static readonly (NativePlatform Platform, NativeArchitecture Architecture)[] Platforms =
    [
        (NativePlatform.Windows, NativeArchitecture.X64), (NativePlatform.MacOS, NativeArchitecture.Arm64), (NativePlatform.Android, NativeArchitecture.Arm64)
    ];

    private static readonly NativeConfiguration[] Configurations = [NativeConfiguration.Development, NativeConfiguration.Release];

    /// <summary>평가한 타깃 하나다. Built는 타깃이 짓는 모듈 전부(링크 폐포, 켠 플러그인 모듈 포함)다.</summary>
    public sealed record EvaluatedTarget(string Name, TargetKind Kind, IReadOnlySet<string> Built);

    /// <summary>저장소 규칙을 플랫폼과 구성마다 평가해 검사한다.</summary>
    /// <exception cref="FileNotFoundException">규칙 어셈블리가 없다.</exception>
    public static IReadOnlyList<CheckFailure> Check(string root, string rulesAssembly)
    {
        root = Path.GetFullPath(root);
        if (!File.Exists(rulesAssembly))
        {
            throw new FileNotFoundException($"rules assembly {rulesAssembly} is missing; build Programs/Rocks.Tools.csproj first", rulesAssembly);
        }

        var failures = new List<CheckFailure>();
        // 검사하는 동안 소스 트리는 그대로라고 본다(평가 여섯 번이 같은 폴더를 다시 읽지 않게).
        var snapshot = new SourceTreeSnapshot();
        foreach ((NativePlatform platform, NativeArchitecture architecture) in Platforms)
        {
            foreach (NativeConfiguration configuration in Configurations)
            {
                var context = new BuildContext(root, Path.Combine(root, "out", "policy-runtime"), platform, architecture, configuration) { Snapshot = snapshot };
                LoadedRuleSet rules = RuleLoader.LoadAll(rulesAssembly, context);
                var byName = rules.Modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
                var targets = new List<EvaluatedTarget>();
                foreach (TargetRules target in rules.Targets.Where(target => RuleLoader.SupportsPlatform(target.Type, platform)))
                {
                    try
                    {
                        var set = DescriptorModuleSet.Resolve(DescriptorOwner.ForEngine(target.Name, target.Plugins, root) with
                        {
                            AllowEnginePluginsEnabledByDefault = target.AllowEnginePluginsEnabledByDefault
                        }, rules.Plugins, platform, configuration, target.Kind);
                        set.Apply(rules.Modules, target.Modules);
                        targets.Add(new(target.Name, target.Kind, LinkClosure.Reachable([.. target.Modules, .. set.IncludedPluginModules], byName)));
                    }
                    catch (DescriptorException error)
                    {
                        failures.Add(new($"target {target.Name}", 0, Rule, $"{Rule}: target {target.Name} ({platform} {configuration}): {error.Message}"));
                    }
                }

                failures.AddRange(Analyze(rules.Modules, targets, platform, configuration));
            }
        }

        return failures;
    }

    /// <summary>한 플랫폼과 구성의 평가 결과를 검사한다. 규칙 평가와 떨어진 순수 함수다(음성 대조 시험이 직접 부른다).</summary>
    public static IReadOnlyList<CheckFailure> Analyze(IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<EvaluatedTarget> targets, NativePlatform platform,
        NativeConfiguration configuration)
    {
        var failures = new List<CheckFailure>();
        void Fail(string where, string message) => failures.Add(new(where, 0, Rule, $"{Rule}: {message} ({platform} {configuration})"));
        string[] exported = [GameTarget, .. RuleLoader.SupportsPlatform(TargetType.Server, platform) ? new[] { ServerTarget } : []];
        foreach (string name in exported)
        {
            if (targets.FirstOrDefault(target => target.Name == name) is not { } target)
            {
                Fail($"target {name}", $"the installed SDK target {name} is missing");
                continue;
            }

            foreach (string module in EngineRuntimeModules.For(target.Kind, modules).Where(module => !target.Built.Contains(module)))
            {
                Fail($"module {module}", $"target {name} does not build module {module}; set BuildAllRuntimeModules on the target, or declare SdkExclusionReason in " +
                    "the module rule");
            }

            foreach (NativeModuleInput module in EngineRuntimeModules.ExcludedFrom(target.Kind, modules).Where(module => target.Built.Contains(module.Name)))
            {
                Fail($"module {module.Name}", $"module {module.Name} declares SdkExclusionReason but a module of target {name} depends on it, so it is in the installed " +
                    "SDK anyway; remove the dependency or the declaration");
            }
        }

        EvaluatedTarget[] others = [.. targets.Where(target => !exported.Contains(target.Name, StringComparer.Ordinal) && !target.Kind.HasEditorData)];
        foreach (NativeModuleInput module in modules.Where(module => EngineRuntimeModules.Contains(module) && module.SdkExclusionReason is not null))
        {
            if (!others.Any(target => target.Built.Contains(module.Name)))
            {
                Fail($"module {module.Name}", $"module {module.Name} is left out of the installed SDK and no other target without editor data builds it, so nothing " +
                    "compiles it the way a game does");
            }
        }

        return failures;
    }
}
