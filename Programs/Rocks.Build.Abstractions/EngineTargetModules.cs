using Rocks.Build.Descriptors;

namespace Rocks.Build.Rules;

/// <summary>
/// 엔진 저장소 타깃 하나가 실제로 짓는 모듈이다(Docs/Design/BuildTargets 3.3·3.9절). 켠 플러그인을 적용하고, 그 타깃과 구성에 들어갈 수 없는 모듈에 닿는지 검사한다.
/// 빌드 계획과 정책(<c>target-reach</c>)이 같은 함수를 쓴다. 디렉터리를 만들거나 파일을 쓰지 않는다. 사용 예:
/// <code>
/// EngineTargetModules plan = EngineTargetModules.Resolve(target, rules.Modules, rules.Plugins, root, platform, configuration);
/// </code>
/// </summary>
/// <param name="PluginSet">타깃의 기술자 모듈 집합.</param>
/// <param name="Modules">플러그인과 스크립트 기능을 적용한 모든 모듈.</param>
/// <param name="BuildRoots">빌드가 시작하는 모듈 이름. 타깃이 고른 모듈, 켠 플러그인의 모듈, 스크립트 기능 모듈이다.</param>
public sealed record EngineTargetModules(DescriptorModuleSet PluginSet, IReadOnlyList<NativeModuleInput> Modules, string[] BuildRoots)
{
    /// <summary>타깃의 모듈을 풀고 검사한다. modules는 규칙 로더가 준 모든 모듈, plugins는 <c>Engine/Plugins</c>에서 찾은 모든 플러그인이다.</summary>
    /// <exception cref="DescriptorException">플러그인 해석 오류(<see cref="EngineTargetPlugins.Resolve"/>).</exception>
    /// <exception cref="ArgumentException">타깃과 구성에 들어갈 수 없는 모듈에 닿는다(<see cref="ModuleTypeRules.ValidateReach"/>,
    /// <see cref="ScriptPolicies.ValidateReach"/>).</exception>
    public static EngineTargetModules Resolve(TargetRules target, IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<PluginDescriptor> plugins,
        string root, NativePlatform platform, NativeConfiguration configuration)
    {
        DescriptorModuleSet pluginSet = EngineTargetPlugins.Resolve(target, modules, plugins, root, platform, configuration);
        (IReadOnlyList<NativeModuleInput> ruleModules, IReadOnlyList<string> featureModules) = target.ScriptPolicies.LinkFeatures(target.Kind,
            configuration, pluginSet.LinkIntoPrimary(pluginSet.Apply(modules, target.Modules), target.Modules), target.Modules);
        string[] buildRoots = [.. target.Modules.Concat(pluginSet.IncludedPluginModules).Concat(featureModules)
            .Distinct(StringComparer.OrdinalIgnoreCase)];
        ModuleTypeRules.ValidateReach(target.Kind, configuration, ruleModules, buildRoots);
        target.ScriptPolicies.ValidateReach(target.Kind, configuration, ruleModules, buildRoots);
        return new(pluginSet, ruleModules, buildRoots);
    }
}
