using Rocks.Build.Descriptors;

namespace Rocks.Build;

/// <summary>
/// 게임이 쓸 수 있는 엔진 모듈, 곧 <c>Core/Source/Runtime</c>과 <c>Engine/Source/Runtime</c>의 모듈을 고른다(Docs/Design/BuildTargets 3.14절 BD54).
/// 설치 SDK로 내보내는 타깃(<c>TargetRules.BuildAllRuntimeModules</c>)이 짓는 목록, SDK가 싣지 않은 모듈의 까닭, 정책
/// <c>engine-runtime-coverage</c>가 같은 판정을 쓴다. 사용 예:
/// <code>
/// IReadOnlyList&lt;string&gt; built = EngineRuntimeModules.For(new TargetKind(TargetType.Server), rules.Modules);
/// </code>
/// </summary>
public static class EngineRuntimeModules
{
    private static readonly string[] Folders = ["Core/Source/Runtime/", "Engine/Source/Runtime/"];

    /// <summary>엔진 런타임 폴더의 라이브러리 모듈인가다. 실행 파일과 시험 전용 모듈(BD62)은 아니다.</summary>
    public static bool Contains(NativeModuleInput module) =>
        module.Kind != NativeModuleKind.Executable && !module.TestOnly && module.ModuleDirectory is { } directory &&
        Folders.Any(folder => (directory.Replace('\\', '/').TrimEnd('/') + "/").StartsWith(folder, StringComparison.Ordinal));

    /// <summary>
    /// 이 타깃 종류에 들어가는 엔진 런타임 모듈의 이름이다(이름 순). SDK에서 뺀다고 선언한 모듈(<see cref="NativeModuleInput.SdkExclusionReason"/>)은
    /// 없다. 런타임 폴더의 type은 구성과 무관하게 들어가고 빠지므로 구성은 받지 않는다.
    /// </summary>
    public static IReadOnlyList<string> For(TargetKind target, IReadOnlyList<NativeModuleInput> modules) =>
        [.. Fitting(target, modules).Where(module => module.SdkExclusionReason is null).Select(module => module.Name)];

    /// <summary>이 타깃 종류에 들어가지만 SDK에서 뺀다고 선언한 엔진 런타임 모듈이다(이름 순). SdkExclusionReason이 까닭이다.</summary>
    public static IReadOnlyList<NativeModuleInput> ExcludedFrom(TargetKind target, IReadOnlyList<NativeModuleInput> modules) =>
        [.. Fitting(target, modules).Where(module => module.SdkExclusionReason is not null)];

    /// <summary>이 타깃 종류에 들어가는 type의 모듈인가다(모든 구성에서).</summary>
    public static bool Fits(TargetKind target, ModuleType type) =>
        Enum.GetValues<NativeConfiguration>().All(configuration => ModuleTypeRules.Allows(target, configuration, type));

    private static IEnumerable<NativeModuleInput> Fitting(TargetKind target, IReadOnlyList<NativeModuleInput> modules) =>
        modules.Where(module => Contains(module) && Fits(target, module.Type)).OrderBy(module => module.Name, StringComparer.Ordinal);
}
