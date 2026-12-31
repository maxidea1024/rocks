using Rocks.Build;
using Rocks.Build.Descriptors;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 셰이더 타입을 등록하는 모듈 하나다. 플러그인 모듈의 종류·단계·플랫폼은 기술자의 값이고, 엔진 모듈은 규칙의 값이다(Plugin이 null).
/// Platforms가 null이면 모든 플랫폼이다(플러그인은 플러그인과 모듈이 모두 지원하는 것).
/// </summary>
public sealed record ShaderTypeModule(string Name, ModuleType Type, LoadingPhase LoadingPhase, string? Plugin = null,
    IReadOnlyList<NativePlatform>? Platforms = null)
{
    /// <summary>게임에 들어가는 종류인지다. 쿠커가 이 모듈의 타입을 쿠킹해야 한다.</summary>
    public bool Ships => Type is ModuleType.Runtime or ModuleType.ClientOnly;

    /// <summary>platform에서 이 모듈을 쓰는지다.</summary>
    public bool SupportsPlatform(NativePlatform platform) => Platforms is null || Platforms.Contains(platform);
}

/// <summary>
/// 셰이더 타입 모듈의 규칙이다(Docs/Design/ShaderSystem 16.7절 SSD111, rule <c>cooker-module-set</c>). 쿠킹한 라이브러리는 그 안의 셰이더 타입 목록이
/// 여는 실행 파일의 것과 같아야 열린다. 그래서 쿠커와 게임이 같은 셰이더 타입 모듈을 시작해야 한다. <see cref="CookerModuleSet.Check"/>가
/// 저장소 규칙으로 부르고, 음성 대조 시험은 두 함수를 직접 부른다.
/// </summary>
public static class ShaderTypeModules
{
    /// <summary>
    /// 이름에 맞는 모듈을 규칙과 플러그인 기술자에서 찾는다. 규칙이 없는 이름은 failures에 더한다(소스가 있는데 빌드하지 않는 모듈이다).
    /// </summary>
    public static IReadOnlyList<ShaderTypeModule> Describe(IReadOnlyList<string> names, IReadOnlyList<NativeModuleInput> modules,
        IReadOnlyList<PluginDescriptor> plugins, List<CheckFailure> failures)
    {
        List<ShaderTypeModule> described = [];
        foreach (string name in names)
        {
            PluginDescriptor? plugin = plugins.FirstOrDefault(candidate =>
                candidate.Modules.Any(module => module.Name.Equals(name, StringComparison.OrdinalIgnoreCase)));
            if (plugin is not null)
            {
                ModuleDescriptor module = plugin.Modules.First(candidate => candidate.Name.Equals(name, StringComparison.OrdinalIgnoreCase));
                NativePlatform[] platforms = [.. Enum.GetValues<NativePlatform>().Where(platform =>
                    module.SupportsPlatform(platform) && (plugin.Platforms is null || plugin.Platforms.Contains(platform)))];
                described.Add(new(module.Name, module.Type, module.LoadingPhase, plugin.Name, platforms));
            }
            else if (modules.FirstOrDefault(module => module.Name == name) is { } rule)
            {
                described.Add(new(name, rule.Type, rule.LoadingPhase));
            }
            else
            {
                failures.Add(Failure($"module {name}", $"module {name} registers shader types but has no build rule"));
            }
        }

        return described;
    }

    /// <summary>
    /// 모듈마다의 규칙이다. 단계가 PostEngineInit이면 등록부가 이미 닫혀 등록이 실패한다. 엔진 모듈은 Runtime·ClientOnly여야 하고, 플러그인
    /// 모듈은 Editor도 된다. Developer 모듈은 Release 게임에서 빠지므로 어느 쪽도 안 된다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> CheckDeclarations(IReadOnlyList<ShaderTypeModule> modules)
    {
        List<CheckFailure> failures = [];
        foreach (ShaderTypeModule module in modules)
        {
            if (module.LoadingPhase == LoadingPhase.PostEngineInit)
            {
                failures.Add(Failure($"module {module.Name}", $"module {module.Name} registers shader types but starts at PostEngineInit, " +
                    "after the shader type registry is frozen"));
            }

            if (!module.Ships && !(module.Plugin is not null && module.Type == ModuleType.Editor))
            {
                failures.Add(Failure($"module {module.Name}", $"module {module.Name} registers shader types but is a {module.Type} module; use " +
                    (module.Plugin is null ? "Runtime or ClientOnly" : "Runtime, ClientOnly or Editor")));
            }
        }

        return failures;
    }

    /// <summary>
    /// 쿠커와 출시 타깃의 링크 폐포(모듈 이름)를 견준다.
    /// <list type="bullet">
    /// <item>엔진의 셰이더 타입 모듈은 쿠커와 출시 타깃마다 같다. 하나라도 다르면 쿠킹한 라이브러리가 열리지 않는다. 셰이더 타입 모듈이 하나도 없는
    /// 타깃은 쿠킹본을 열지 않으므로 보지 않는다.</item>
    /// <item>이 플랫폼을 지원하는 엔진 플러그인의 게임용 셰이더 타입 모듈은 쿠커에 있다. 없으면 그 플러그인을 켠 게임을 쿠킹할 수 없다.</item>
    /// </list>
    /// </summary>
    public static IReadOnlyList<CheckFailure> CheckClosures(IReadOnlyList<ShaderTypeModule> modules, IReadOnlySet<string> cooker,
        IReadOnlyList<(string Name, IReadOnlySet<string> Modules)> shippingTargets, NativePlatform platform)
    {
        List<CheckFailure> failures = [];
        string[] engine = [.. modules.Where(module => module.Plugin is null).Select(module => module.Name)];
        foreach ((string target, IReadOnlySet<string> linked) in shippingTargets)
        {
            if (!engine.Any(linked.Contains))
            {
                continue;
            }

            foreach (string name in engine.Where(name => cooker.Contains(name) != linked.Contains(name)))
            {
                (string has, string lacks) = cooker.Contains(name) ? (CookerModuleSet.CookerTarget, target) : (target, CookerModuleSet.CookerTarget);
                failures.Add(Failure($"target {target}", $"shader type module {name} is linked into {has} but not into {lacks} ({platform} Release); " +
                    "the cooked shader library would not open"));
            }
        }

        foreach (ShaderTypeModule module in modules.Where(module => module.Plugin is not null && module.Ships && module.SupportsPlatform(platform)))
        {
            if (!cooker.Contains(module.Name))
            {
                failures.Add(Failure($"target {CookerModuleSet.CookerTarget}", $"shader type module {module.Name} of plugin {module.Plugin} is not linked " +
                    $"into the {CookerModuleSet.CookerTarget} ({platform} Release); enable the plugin in that target"));
            }
        }

        return failures;
    }

    private static CheckFailure Failure(string where, string message) => new(where, 0, "cooker-module-set", message);
}
