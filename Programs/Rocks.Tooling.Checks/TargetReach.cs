using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 저장소의 모든 타깃을 플랫폼과 구성마다 계획해, 들어갈 수 없는 모듈에 닿는 타깃을 찾는다(rule id <c>target-reach</c>, Docs/Design/BuildTargets 3.3절). 빌드 계획도 같은
/// 검사를 하지만 그 타깃을 지을 때만 한다. 따로는 맞는 두 커밋을 합친 뒤 아무도 짓지 않은 타깃이 막혀 있는 것을 여기서 본다.
/// </summary>
public static class TargetReach
{
    /// <summary>정책의 rule id다.</summary>
    public const string Rule = "target-reach";

    // 계획하는 플랫폼과 아키텍처다. Program 타깃은 개발 호스트(HostPlatforms)에서만 본다.
    private static readonly (NativePlatform Platform, NativeArchitecture Architecture)[] Platforms =
    [
        (NativePlatform.Windows, NativeArchitecture.X64), (NativePlatform.MacOS, NativeArchitecture.Arm64),
        (NativePlatform.Android, NativeArchitecture.Arm64), (NativePlatform.IOS, NativeArchitecture.Arm64)
    ];

    private static readonly NativePlatform[] HostPlatforms = [NativePlatform.Windows, NativePlatform.MacOS];

    // Asan과 Coverage는 Debug와 같은 규칙을 받는다.
    private static readonly NativeConfiguration[] Configurations =
        [NativeConfiguration.Debug, NativeConfiguration.Development, NativeConfiguration.Release];

    /// <summary>
    /// 저장소 규칙을 검사한다. 사용 예: <c>TargetReach.Check(root, ReleaseExclusion.DefaultRulesAssembly(root))</c>.
    /// </summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="rulesAssembly">규칙 어셈블리의 경로.</param>
    /// <returns>계획할 수 없는 타깃, 플랫폼, 구성마다 한 항목.</returns>
    /// <exception cref="FileNotFoundException">규칙 어셈블리가 없다(먼저 <c>dotnet build Programs/Rocks.Tools.csproj</c>).</exception>
    public static IReadOnlyList<CheckFailure> Check(string root, string rulesAssembly)
    {
        root = Path.GetFullPath(root);
        if (!File.Exists(rulesAssembly))
        {
            throw new FileNotFoundException($"rules assembly {rulesAssembly} is missing; build Programs/Rocks.Tools.csproj first", rulesAssembly);
        }

        List<CheckFailure> failures = [];
        foreach ((NativePlatform platform, NativeArchitecture architecture) in Platforms)
        {
            foreach (NativeConfiguration configuration in Configurations)
            {
                var context = new BuildContext(root, Path.Combine(root, "out", "policy-reach"), platform, architecture, configuration);
                failures.AddRange(Failures(RuleLoader.LoadAll(rulesAssembly, context), root, platform, configuration));
            }
        }

        return failures;
    }

    /// <summary>한 플랫폼과 구성으로 평가한 규칙의 타깃들을 검사한다. 규칙 어셈블리와 떨어진 함수다(음성 대조 시험이 직접 부른다).</summary>
    /// <param name="rules">평가한 규칙.</param>
    /// <param name="root">저장소 루트.</param>
    /// <param name="platform">규칙을 평가한 플랫폼.</param>
    /// <param name="configuration">규칙을 평가한 구성.</param>
    /// <returns>계획할 수 없는 타깃마다 한 항목.</returns>
    public static IReadOnlyList<CheckFailure> Failures(LoadedRuleSet rules, string root, NativePlatform platform, NativeConfiguration configuration)
    {
        // 받지 않은 서드파티 파일은 이 컴퓨터의 상태이지 규칙의 잘못이 아니다.
        NativeModuleInput[] modules = [.. rules.Modules.Select(module => module with { UnavailableReason = null })];
        List<CheckFailure> failures = [];
        foreach (TargetRules target in rules.Targets.Where(target => Evaluates(target.Type, platform)))
        {
            try
            {
                EngineTargetModules.Resolve(target, modules, rules.Plugins, root, platform, configuration);
            }
            catch (Exception error) when (error is ArgumentException or DescriptorException)
            {
                failures.Add(new($"target {target.Name}", 0, Rule, $"{platform} {configuration}: {error.Message}"));
            }
        }

        return failures;
    }

    private static bool Evaluates(TargetType type, NativePlatform platform) =>
        type == TargetType.Program ? HostPlatforms.Contains(platform) : RuleLoader.SupportsPlatform(type, platform);
}
