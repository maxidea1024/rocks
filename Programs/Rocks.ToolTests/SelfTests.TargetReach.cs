using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// self 시험 중 타깃 도달 정책(target-reach, Docs/Design/BuildTargets 3.3절)이다: 저장소 전체 실행과 양성·음성 대조.
internal static partial class SelfTests
{
    private static void RegisterTargetReachPolicy(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryTargetReach",
            () => NoFailures(TargetReach.Check(options.Root, ReleaseExclusion.DefaultRulesAssembly(options.Root))));
        suite.Add("Policy.TargetReachControls", TargetReachControls);
    }

    private static void TargetReachControls()
    {
        using TemporaryDirectory temporary = new();
        NativeModuleInput fixture = new() { Name = "ProbeTestFixtures", Type = ModuleType.Developer, TestOnly = true };
        NativeModuleInput editor = new() { Name = "ProbeEditor", Type = ModuleType.Editor };
        NativeModuleInput app = new() { Name = "App", Kind = NativeModuleKind.Executable };

        IReadOnlyList<CheckFailure> Check(TargetType type, NativePlatform platform, params NativeModuleInput[] modules) =>
            TargetReach.Failures(new LoadedRuleSet(modules, [new ReachTarget(type)]), temporary.Root, platform, NativeConfiguration.Development);

        NativeModuleInput usesFixture = app with { PublicDependencies = [fixture.Name] };
        foreach (TargetType type in new[] { TargetType.Game, TargetType.Client, TargetType.Server, TargetType.Editor })
        {
            IReadOnlyList<CheckFailure> failures = Check(type, NativePlatform.Windows, usesFixture, fixture);
            Verify.That(failures.Count == 1 && failures[0].Rule == TargetReach.Rule && failures[0].ToString().Contains(fixture.Name, StringComparison.Ordinal) &&
                failures[0].ToString().Contains("Windows Development", StringComparison.Ordinal), $"a {type} target that reaches a test-only module must fail");
        }

        NoFailures(Check(TargetType.Program, NativePlatform.Windows, usesFixture, fixture));
        NoFailures(Check(TargetType.Game, NativePlatform.Windows, app, fixture));
        Verify.That(Check(TargetType.Game, NativePlatform.MacOS, app with { PublicDependencies = [editor.Name] }, editor).Count == 1,
            "a Game target that reaches an Editor module must fail");
        // 서버는 Windows에서만, 프로그램은 개발 호스트에서만 본다.
        NoFailures(Check(TargetType.Server, NativePlatform.MacOS, usesFixture, fixture));
        // 이 컴퓨터가 받지 않은 서드파티는 규칙의 잘못이 아니다.
        NoFailures(Check(TargetType.Game, NativePlatform.Windows, app with { PublicDependencies = ["Sdk"] },
            new NativeModuleInput { Name = "Sdk", UnavailableReason = "not downloaded" }));
    }

    private sealed class ReachTarget(TargetType type) : TargetRules
    {
        public override string Name => "Probe";

        public override TargetType Type => type;

        public override IReadOnlyList<string> Modules => ["App"];
    }
}
