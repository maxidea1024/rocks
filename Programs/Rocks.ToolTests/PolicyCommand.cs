using System.Runtime.ExceptionServices;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// policy 명령이다. 저장소 정책 검사를 여러 스레드로 나눠 돌린다. 검사는 서로 독립이고(저장소를 읽기만 하고 결과를 돌려준다),
// 출력은 스레드 수와 상관없이 목록 순서다.
internal static class PolicyCommand
{
    // 검사 하나의 결과. Failures는 종료 코드를 정하고, Messages는 출력만 한다.
    internal sealed record Outcome(IEnumerable<CheckFailure> Failures, IReadOnlyList<string>? Messages = null);

    // --jobs가 없을 때 함께 돌릴 검사 수. 같은 기계에서 도는 빌드에 CPU를 남기려고 코어 수만큼 쓰지 않는다.
    private const int DefaultJobs = 4;

    // 위반이 없으면 0, 있으면 1을 돌려준다.
    public static int Run(Options options)
    {
        string root = options.Root;
        List<Func<Outcome>> checks = Checks(root, options.Optional("rules") ?? ReleaseExclusion.DefaultRulesAssembly(root));
        if (options.Optional("compile-commands") is string database)
        {
            checks.Add(() => new(PolicyChecks.CompilationDatabase(database)));
        }

        // 검사들은 같은 소스를 읽는다. 한 번 읽은 것을 나눠 쓴다.
        using PolicySources sources = PolicySources.Share(root);
        return Run(checks, options.Jobs(Math.Min(DefaultJobs, Environment.ProcessorCount)), Console.Out, Console.Error);
    }

    // checks를 jobs개까지 함께 돌리고 결과를 checks 순서로 쓴다. 검사가 예외를 던져도 나머지를
    // 끝까지 돌린 뒤, 목록에서 가장 앞선 예외 하나를 던진다.
    internal static int Run(IReadOnlyList<Func<Outcome>> checks, int jobs, TextWriter output, TextWriter error)
    {
        var failures = new List<CheckFailure>[checks.Count];
        var messages = new IReadOnlyList<string>[checks.Count];
        var exceptions = new Exception?[checks.Count];
        int next = -1;
        Parallel.For(0, Math.Min(jobs, checks.Count), new ParallelOptions { MaxDegreeOfParallelism = jobs }, _ =>
        {
            for (int index = Interlocked.Increment(ref next); index < checks.Count; index = Interlocked.Increment(ref next))
            {
                try
                {
                    // 검사는 지연 열거를 돌려줄 수 있다. 여기서 끝까지 열거해야 이 스레드에서 돈다.
                    Outcome outcome = checks[index]();
                    failures[index] = [.. outcome.Failures];
                    messages[index] = outcome.Messages ?? [];
                }
                catch (Exception exception)
                {
                    exceptions[index] = exception;
                }
            }
        });

        if (exceptions.FirstOrDefault(exception => exception is not null) is Exception first)
        {
            ExceptionDispatchInfo.Throw(first);
        }

        foreach (string message in messages.SelectMany(list => list))
        {
            output.WriteLine(message);
        }

        foreach (CheckFailure failure in failures.SelectMany(list => list))
        {
            error.WriteLine(failure);
        }

        return failures.All(list => list.Count == 0) ? 0 : 1;
    }

    // 오래 걸리는 검사를 앞에 둔다. 뒤에 두면 다른 스레드가 다 끝난 뒤 혼자 남아 전체가 길어진다.
    private static List<Func<Outcome>> Checks(string root, string rulesAssembly)
    {
        return
        [
            // Release 배제(셰이더 시스템 9절). 알려진 예외는 실패가 아니지만 조용히 넘기지 않고 출력한다.
            () =>
            {
                ReleaseExclusionResult result = ReleaseExclusion.Check(root, rulesAssembly);
                return new(result.Failures, [.. result.Notices.Select(notice => "note: " + notice)]);
            },
            // 모든 타깃은 자기 종류와 구성에 들어가는 모듈만 짓는다(Docs/Design/BuildTargets 3.3절).
            () => new(TargetReach.Check(root, rulesAssembly)),
            // 쿠커 모듈 집합(Docs/Design/BuildTargets 3.10절 BS10): Commandlet ⊇ 출시 타깃의 엔진 Runtime·ClientOnly 모듈.
            () => new(CookerModuleSet.Check(root, rulesAssembly)),
            () => new(EngineRuntimeCoverage.Check(root, rulesAssembly)),
            // 에디터는 리플렉션 타입이 있는 모듈을 모두 싣고 시작한다(Docs/Design/BuildTargets 3.3절 BD71).
            () => new(EditorReflectionModules.Check(root, rulesAssembly)),
            // 유니티 묶음 충돌(Docs/Design/UnityBuildPch.ko.md 9.2절). 유니티를 켠 모듈만 본다.
            () => new(PolicyChecks.UnityCollisions(root, rulesAssembly)),
            // PCH 헤더는 빌드가 강제 include한다 — 소스와 헤더가 직접 include하지 않는다(같은 문서 8.1·10절).
            () => new(PolicyChecks.PchHeaderIncludes(root, rulesAssembly)),
            // Windows SDK 헤더는 Windows 플랫폼의 모든 모듈에서 감싸서 include한다(같은 문서 6.1절 "매크로를 남기는 헤더").
            () => new(PolicyChecks.WindowsMacroLeaks(root, rulesAssembly)),
            // 시험 전용 모듈의 선언은 규칙을 평가한 값과 소스로 읽은 값이 같다(Docs/Design/BuildTargets 3.3절 BD62).
            () => new(PolicyChecks.TestOnlyDeclarations(root, rulesAssembly)),
            () => new(PolicyChecks.Runtime(root)),
            () => new(PolicyChecks.ReflectionAnnotations(root)),
            () => new(PolicyChecks.ModuleGeneratedHeaderIncludes(root)),
            () => new(PolicyChecks.PlatformBoundary(root)),
            () => new(PolicyChecks.PlacementNewHeaders(root)),
            () => new(PolicyChecks.PublicHeaderStaticStorage(root)),
            () => new(PolicyChecks.PublicHeaderTypeTags(root)),
            () => new(PolicyChecks.DiagnosticCodeList(root)),
            () => new(PolicyChecks.ModuleApiMacros(root)),
            () => new(PolicyChecks.TargetMacros(root)),
            () => new(PolicyChecks.TargetIntrinsics(root)),
            () => new(PolicyChecks.TestAccess(root)),
            () => new(PolicyChecks.SourceWarnings(root)),
            () => new(PolicyChecks.OptimizationOverrides(root)),
            () => new(PolicyChecks.CompilerBuiltins(root)),
            () => new(PolicyChecks.RawLimitLiterals(root)),
            () => new(PolicyChecks.InitializerListDeductions(root)),
            () => new(PolicyChecks.CVarRegistrations(root)),
            () => new(PolicyChecks.ShaderTypeRegistrations(root)),
            () => new(PolicyChecks.CompileTimeMessages(root)),
            () => new(PolicyChecks.EnglishSourceLiterals(root)),
            () => new(PolicyChecks.EnglishBuildFiles(root)),
            () => new(PolicyChecks.DeterministicMathSources(root)),
            () => new(PolicyChecks.CrtNumberConversions(root)),
            () => new(UnicodeTables.Check(root)),
            () => new(UnicodeBlockTableGenerator.Check(root)),
            () => new(CldrTables.Check(root)),
            () => new(CollationTables.Check(root)),
            () => new(Json5UnicodeTablesGenerator.Check(root)),
            () => new(MathTables.Check(root)),
            () => new(NumberTables.Check(root)),
            () => new(UeUiParityTables.Check(root)),
            () => new(UeUiParityDifferenceTable.Check(root)),
            () => new(PolicyChecks.PythonFreeMainPath(root)),
            () => new(PolicyChecks.ThirdParty(root)),
            () => new(PolicyChecks.EmbreeApproximations(root)),
            () => new(PolicyChecks.DerivedSources(root)),
            () => new(PolicyChecks.ForeignEngineBoundary(root)),
            () => new(PolicyChecks.UiRenderBoundary(root)),
            () => new(PolicyChecks.EditorBackendHeadless(root)),
            () => new(PolicyChecks.UiElementCasts(root)),
            () => new(PolicyChecks.UiDestructorUserCode(root)),
            () => new(PolicyChecks.PluginModuleRules(root)),
            () => new(PolicyChecks.ModuleTypeForwarding(root)),
            () => new(PolicyChecks.ShaderToolReferences(root)),
            () => new(PolicyChecks.PinnedWarpUse(root)),
            () => new(PolicyChecks.ProcessEntryPoints(root)),
            () => new(PolicyChecks.NodeGraphBoundary(root)),
            () => new(PolicyChecks.MaterialNodeCatalog(root)),
            () => new(PolicyChecks.Sha256Usage(root)),
            () => new(PolicyChecks.StructConstructCalls(root)),
            // 다른 모듈 함수의 주소를 담은 상수(Docs/Design/BuildTargets 3.8절 BS8d8). Modular를 빌드하기 전에는 드러나지 않는다.
            () => new(PolicyChecks.ModularConstantAddresses(root)),
            // 현지화 정책 LP1–LP3(Docs/Design/Localization 3.5절). LP2는 경고라 종료 코드에 넣지 않고 출력한다.
            () =>
            {
                LocalizationPolicyResult result = PolicyChecks.LocalizationPolicy(root);
                return new(result.Failures, [.. result.Warnings.Select(warning => "warning: " + warning)]);
            },
        ];
    }
}
