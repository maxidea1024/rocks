using Rocks.Build.Descriptors;

namespace Rocks.Build.Rules;

/// <summary>
/// 엔진 저장소 타깃의 규칙으로 엔진 플러그인을 푼다(Docs/Design/BuildTargets 3.9절, 3.14절 BD56). 빌드와 규칙을 평가하는 정책이 같은 함수를 써서, 타깃 규칙의
/// 플러그인 설정이 늘어도 한쪽만 모르는 일이 없게 한다. 사용 예:
/// <code>
/// DescriptorModuleSet set = EngineTargetPlugins.Resolve(target, rules.Modules, rules.Plugins, root, platform, configuration);
/// IReadOnlyList&lt;NativeModuleInput&gt; modules = set.Apply(rules.Modules, target.Modules);
/// </code>
/// </summary>
public static class EngineTargetPlugins
{
    /// <summary>
    /// 타깃의 기술자 모듈 집합이다. modules는 규칙 로더가 준 모든 모듈, plugins는 <c>Engine/Plugins</c>에서 찾은 모든 플러그인이다.
    /// </summary>
    /// <exception cref="DescriptorException">없는 플러그인을 켜거나, 켠 플러그인이 플랫폼을 지원하지 않는 것 같은 기술자 오류.</exception>
    public static DescriptorModuleSet Resolve(TargetRules target, IReadOnlyList<NativeModuleInput> modules, IReadOnlyList<PluginDescriptor> plugins,
        string root, NativePlatform platform, NativeConfiguration configuration)
    {
        DescriptorOwner owner = DescriptorOwner.ForEngine(target.Name, target.Plugins, root) with
        {
            AllowEnginePluginsEnabledByDefault = target.AllowEnginePluginsEnabledByDefault,
            CarryAllPlugins = target.CarryAllEnginePlugins,
            SdkExclusions = modules.Where(module => module.SdkExclusionReason is not null)
                .ToDictionary(module => module.Name, module => module.SdkExclusionReason!, StringComparer.Ordinal)
        };
        return DescriptorModuleSet.Resolve(owner, plugins, platform, configuration, target.Kind);
    }
}
