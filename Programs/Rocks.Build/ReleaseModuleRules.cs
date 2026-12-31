using Rocks.Build.Rules;

namespace Rocks.Build;

/// <summary>
/// 출시 실행 파일(Game, Client, Server의 Release)에 들어가면 안 되는 플랫폼 모듈이다. 엔진 저장소의 타깃은 정책 <c>release-windows-opengl</c>
/// (Release 배제)이 보고, 설치 SDK로 짓는 게임은 게임 계획이 이 검사를 부른다(Docs/Design/BuildTargets 3.14절 BD54). 사용 예:
/// <c>ReleaseModuleRules.ValidateReach(target.Kind, configuration, platform, modules, roots);</c>
/// </summary>
public static class ReleaseModuleRules
{
    /// <summary>Windows에서는 개발용 미리보기(GLES31_PC)에만 쓰는 그래픽 모듈이다(UE와 같다).</summary>
    public const string OpenGLModule = "OpenGLGraphics";

    /// <summary>이 플랫폼의 출시 실행 파일이 이 모듈을 링크하면 안 되는가다.</summary>
    public static bool Rejects(NativePlatform platform, string module) =>
        platform == NativePlatform.Windows && string.Equals(module, OpenGLModule, StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// roots에서 링크 의존, 플러그인 모듈, 동적 모듈로 닿는 모듈을 본다. Release가 아니거나 타깃이 Game, Client, Server가 아니면 아무것도 보지 않는다.
    /// </summary>
    /// <exception cref="ArgumentException">출시 실행 파일에 들어가면 안 되는 모듈에 닿는다.</exception>
    public static void ValidateReach(TargetKind target, NativeConfiguration configuration, NativePlatform platform, IReadOnlyList<NativeModuleInput> modules,
        IReadOnlyList<string> roots)
    {
        if (configuration != NativeConfiguration.Release || target.Type is not (TargetType.Game or TargetType.Client or TargetType.Server))
        {
            return;
        }

        var byName = new Dictionary<string, NativeModuleInput>(StringComparer.OrdinalIgnoreCase);
        foreach (NativeModuleInput module in modules)
        {
            byName.TryAdd(module.Name, module);
        }

        foreach (string name in LinkClosure.Reachable(roots, byName).Where(name => Rejects(platform, name)).Order(StringComparer.Ordinal))
        {
            throw new ArgumentException($"Module {name} is a development preview on {platform}, but the Release {target.Type} build reaches it. Remove the " +
                "dependency, or add it only in Debug and Development (Docs/Design/ShaderSystem section 9).");
        }
    }
}
