using Rocks.Build;

/// <summary>
/// include 소유 모듈 검사(Docs/Design/BuildTargets 3.5절 BD11·BS1b)를 실제 컴파일·의존 기록으로 검사한다. 픽스처(모듈 폴더 = 모듈 이름):
/// Alpha(공개 Alpha/Alpha.h, 비공개 Private/AlphaInternal.h, 시험 도우미 Tests/AlphaTestSupport.h), Beta(Alpha에 공개 의존), Gamma(의존 없음),
/// Delta(Alpha 비공개 폴더를 private include로 받음 — 일부러 보여 주는 허가), Runner(시험 실행 파일, 소스 묶음: Beta/Tests·Gamma/Tests).
/// <list type="bullet">
/// <item>바른 include(공개 의존의 공개 헤더, 허가 폴더, 묶음 대상 환경의 시험 도우미, 추가 모듈, 내부 모듈)는 통과하고 결과에 위반 보고 파일이 없다.</item>
/// <item>위반 하나씩: 의존하지 않은 모듈의 공개 헤더, 의존한 모듈의 비공개 헤더, 묶음 밖 모듈의 시험 도우미, 내부 모듈 없이 비공개 헤더 — 빌드
/// 실패와 문구(소스·헤더·소유 모듈·영역·보는 쪽), 보고 파일.</item>
/// <item>소유 없는 경로(어떤 모듈 폴더에도 없는 헤더)는 보지 않는다. 유니티 묶음은 소스 묶음 경계를 넘지 않는다.</item>
/// <item>공개 헤더 검사 모듈(PublicHeaderCheckOf)의 기록으로 쓰지 않는 공개 의존을 알린다.</item>
/// <item>사전 검사(BS1c): 확실한 위반은 아무것도 컴파일하지 않고 실제 소스와 include 사슬로 알린다. 전처리 조건 안의 위반은 컴파일 뒤의 기록
/// 검사가 잡고, 다른 소스의 컴파일 오류와 함께 난 위반도 한 문구에 나온다. 계획만 세우면 알림이다.</item>
/// </list>
/// </summary>
internal static class IncludeOwnershipTests
{
    public static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        if (request.Toolchain.Platform == NativePlatform.Android)
        {
            return;
        }

        string fixture = Directory.CreateDirectory(Path.Combine(root, "include-ownership")).FullName;
        string Write(string relative, string content)
        {
            string path = Path.GetFullPath(Path.Combine(fixture, relative));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content.Replace("\r\n", "\n", StringComparison.Ordinal));
            return path;
        }

        Write("Alpha/Public/Alpha/Alpha.h", "#pragma once\ninline int AlphaValue() noexcept { return 1; }\n");
        Write("Alpha/Private/AlphaInternal.h", "#pragma once\ninline int AlphaInternal() noexcept { return 2; }\n");
        Write("Alpha/Tests/AlphaTestSupport.h", "#pragma once\ninline int AlphaSupport() noexcept { return 3; }\n");
        Write("Gamma/Public/Gamma/Gamma.h", "#pragma once\ninline int GammaValue() noexcept { return 4; }\n");
        Write("Gamma/Tests/GammaTestSupport.h", "#pragma once\ninline int GammaSupport() noexcept { return 5; }\n");
        Write("Shared/Loose.h", "#pragma once\ninline int Loose() noexcept { return 6; }\n");
        string alpha = Write("Alpha/Private/Alpha.cpp", "#include <Alpha/Alpha.h>\n#include \"AlphaInternal.h\"\nint AlphaLink() noexcept { return AlphaValue() + AlphaInternal(); }\n");
        string beta = Write("Beta/Private/Beta.cpp", "#include <Alpha/Alpha.h>\nint BetaLink() noexcept { return AlphaValue(); }\n");
        string gamma = Write("Gamma/Private/Gamma.cpp", "#include <Gamma/Gamma.h>\nint GammaLink() noexcept { return GammaValue(); }\n");
        string delta = Write("Delta/Private/Delta.cpp", "#include <AlphaInternal.h>\nint DeltaLink() noexcept { return AlphaInternal(); }\n");
        // 묶음 Beta/Tests: Beta 환경(Alpha 공개·시험 영역), Loose(소유 없음). 묶음 Gamma/Tests: 추가 모듈 Alpha(공개·시험), 내부 모듈 Alpha(비공개).
        string betaTest = Write("Beta/Tests/BetaTests.cpp",
            "#include <Alpha/Alpha.h>\n#include \"../../Alpha/Tests/AlphaTestSupport.h\"\n#include \"../../Shared/Loose.h\"\nint BetaTest() noexcept { return AlphaValue() + AlphaSupport() + Loose(); }\n");
        string betaTestTwo = Write("Beta/Tests/BetaMoreTests.cpp", "#include <Alpha/Alpha.h>\nint BetaTestTwo() noexcept { return AlphaValue(); }\n");
        string gammaTest = Write("Gamma/Tests/GammaTests.cpp",
            "#include <Gamma/Gamma.h>\n#include \"../../Alpha/Tests/AlphaTestSupport.h\"\n#include \"../../Alpha/Private/AlphaInternal.h\"\nint GammaTest() noexcept { return GammaValue() + AlphaSupport() + AlphaInternal(); }\n");
        string main = Write("Runner/Private/Main.cpp", "int main() { return 0; }\n");
        string Folder(string name) => Path.Combine(fixture, name);
        NativeModuleInput Library(string name, string source, params string[] dependencies) => new()
        {
            Name = name,
            ModuleDirectory = Folder(name),
            Sources = [source],
            PublicIncludeDirectories = Directory.Exists(Path.Combine(Folder(name), "Public")) ? [Path.Combine(Folder(name), "Public")] : [],
            PublicDependencies = dependencies
        };

        IReadOnlyList<NativeModuleInput> Modules(SourceGroup betaGroup, SourceGroup gammaGroup, string? gammaSource = null, string? betaSource = null) =>
        [
            Library("Alpha", alpha),
            Library("Beta", betaSource ?? beta, "Alpha"),
            Library("Gamma", gammaSource ?? gamma),
            Library("Delta", delta, "Alpha") with { PrivateIncludeDirectories = [Path.Combine(Folder("Alpha"), "Private")] },
            new()
            {
                Name = "Runner", Kind = NativeModuleKind.Executable, ModuleDirectory = Folder("Runner"), Sources = [main, betaTest, betaTestTwo, gammaTest],
                PublicDependencies = ["Beta", "Gamma", "Delta"], SourceGroups = [betaGroup, gammaGroup], Unity = UnityMode.On, UnityAnchorFiles = int.MaxValue
            }
        ];
        SourceGroup betaGroup = new(Folder("Beta/Tests"), "Beta", []);
        SourceGroup gammaGroup = new(Folder("Gamma/Tests"), "Gamma", ["Alpha"], ["Alpha"]);
        var builder = new NativeBuildEngine();
        NativeBuildRequest Request(IReadOnlyList<NativeModuleInput> modules, string folder) => request with
        {
            OutputDirectory = Path.Combine(fixture, folder),
            Modules = modules,
            Targets = ["Runner"],
            LinkType = NativeLinkType.Monolithic,
            Configuration = NativeConfiguration.Debug
        };

        NativeBuildResult clean = await builder.BuildAsync(Request(Modules(betaGroup, gammaGroup), "out"));
        Check(clean.Succeeded, "allowed includes must pass the ownership check: " + clean.Failure);
        Check(!File.Exists(Path.Combine(fixture, "out", IncludeOwnership.ReportFileName)), "a clean build leaves no violation report");
        // 유니티 묶음은 소스 묶음 경계를 넘지 않는다: 두 Beta 시험은 한 묶음이고(앵커가 없어 경계가 없다) Gamma 시험·묶음 밖 Main과 섞이지 않는다.
        string unity = Path.Combine(fixture, "out", UnityBuild.DirectoryName, "Runner");
        string[] batches = [.. (Directory.Exists(unity) ? Directory.GetFiles(unity, "*.cpp") : []).Select(File.ReadAllText)];
        Check(batches.Any(text => text.Contains("BetaTests.cpp", StringComparison.Ordinal) && text.Contains("BetaMoreTests.cpp", StringComparison.Ordinal)),
            "the two Beta tests share a unity batch: " + string.Join(" | ", batches));
        Check(batches.All(text => !(text.Contains("Beta", StringComparison.Ordinal) &&
                (text.Contains("GammaTests.cpp", StringComparison.Ordinal) || text.Contains("Main.cpp", StringComparison.Ordinal)))),
            "a unity batch must not mix two source groups: " + string.Join(" | ", batches));
        pass("include ownership: dependency public headers, include grants, test helpers of the target environment, extra and internal modules");

        async Task Rejects(IReadOnlyList<NativeModuleInput> modules, string folder, string expected, string name)
        {
            NativeBuildResult result = await builder.BuildAsync(Request(modules, folder));
            string report = Path.Combine(fixture, folder, IncludeOwnership.ReportFileName);
            Check(!result.Succeeded && result.Failure is not null && result.Failure.Contains("Include ownership check failed", StringComparison.Ordinal) &&
                result.Failure.Contains(expected, StringComparison.Ordinal) && File.Exists(report),
                $"{name}: expected an ownership failure with '{expected}': {result.Failure}");
            Check(result.ExecutedActions == 0, $"{name}: the violation must be reported before any compilation ({result.ExecutedActions} actions ran)");
        }

        string gammaUsesAlpha = Write("Gamma/Private/GammaUsesAlpha.cpp", "#include \"../../Alpha/Public/Alpha/Alpha.h\"\nint GammaLink() noexcept { return AlphaValue(); }\n");
        await Rejects(Modules(betaGroup, gammaGroup, gammaSource: gammaUsesAlpha), "out-public",
            "Alpha/Public/Alpha/Alpha.h, which is in the public area of module Alpha; it is not visible to module Gamma",
            "a public header of a module the source does not depend on");
        string betaUsesInternal = Write("Beta/Private/BetaUsesInternal.cpp", "#include \"../../Alpha/Private/AlphaInternal.h\"\nint BetaLink() noexcept { return AlphaInternal(); }\n");
        await Rejects(Modules(betaGroup, gammaGroup, betaSource: betaUsesInternal), "out-private",
            "which is in the private area of module Alpha; it is not visible to module Beta", "a private header of a dependency");
        await Rejects(Modules(betaGroup, gammaGroup with { Modules = [], Internals = null }), "out-tests",
            "which is in the tests area of module Alpha; it is not visible to the Gamma source group of module Runner", "a test helper outside the group");
        await Rejects(Modules(betaGroup, gammaGroup with { Internals = null }), "out-internal",
            "which is in the private area of module Alpha; it is not visible to the Gamma source group of module Runner", "a private header without an internal module");
        pass("include ownership: public, private and test areas outside the source's visibility fail the build with the source, header and owner");

        CheckDirectives();
        await CheckPreflightAsync();

        async Task CheckPreflightAsync()
        {
            // 간접 include: 실제 소스와 사이의 헤더를 적는다.
            Write("Gamma/Private/GammaMiddle.h", "#pragma once\n#include \"../../Alpha/Public/Alpha/Alpha.h\"\n");
            string chained = Write("Gamma/Private/GammaChain.cpp", "#include \"GammaMiddle.h\"\nint GammaLink() noexcept { return AlphaValue(); }\n");
            await Rejects(Modules(betaGroup, gammaGroup, gammaSource: chained), "out-chain",
                "Gamma/Private/GammaChain.cpp: includes", "an indirect include names the source");
            await Rejects(Modules(betaGroup, gammaGroup, gammaSource: chained), "out-chain",
                "Gamma/Private/GammaMiddle.h).", "an indirect include names the header between the source and the violation");

            // 따옴표 include가 그 파일의 폴더에는 없고 include한 파일의 폴더와 넓은 include 폴더(저장소 뿌리)에 모두 있으면 사전 검사는 말하지
            // 않는다. clang-cl은 include한 파일의 폴더 것(Gamma 자신의 헤더)을 열고, 경고를 오류로 두는 모듈에서는 그 철자를 거부한다.
            if (request.Toolchain.Platform == NativePlatform.Windows)
            {
                Write("Gamma/Private/Alpha/Private/AlphaInternal.h", "#pragma once\ninline int AlphaInternal() noexcept { return 7; }\n");
                Write("Gamma/Private/Nested/GammaNested.h", "#pragma once\n#include \"Alpha/Private/AlphaInternal.h\"\n");
                string nested = Write("Gamma/Private/GammaNestedUser.cpp",
                    "#include \"Nested/GammaNested.h\"\nint GammaLink() noexcept { return AlphaInternal(); }\n");
                NativeModuleInput[] nestedModules = [.. Modules(betaGroup, gammaGroup, gammaSource: nested).Select(module =>
                    module.Name == "Gamma" ? module with { PrivateIncludeDirectories = [fixture] } : module)];
                NativeBuildResult beside = await builder.BuildAsync(Request(nestedModules, "out-nested"));
                Check(!beside.Succeeded && beside.ExecutedActions != 0 && beside.Failure!.Contains("-Wmicrosoft-include", StringComparison.Ordinal) &&
                    !beside.Failure.Contains("Include ownership", StringComparison.Ordinal),
                    "a quoted include found beside an including file is left to the compiler: " + beside.Failure);
            }

            // 켜지지 않는 조건·주석·문자열 안의 include는 위반이 아니다.
            string quiet = Write("Gamma/Private/GammaQuiet.cpp",
                "#include <Gamma/Gamma.h>\n/*\n#include \"../../Alpha/Public/Alpha/Alpha.h\"\n*/\n#if 0\n#include \"../../Alpha/Public/Alpha/Alpha.h\"\n#endif\n" +
                "const char* GammaText() noexcept { return R\"x(\n#include \"../../Alpha/Public/Alpha/Alpha.h\"\n)x\"; }\nint GammaLink() noexcept { return GammaValue(); }\n");
            NativeBuildResult silent = await builder.BuildAsync(Request(Modules(betaGroup, gammaGroup, gammaSource: quiet), "out-quiet"));
            Check(silent.Succeeded, "includes in disabled conditions, comments and literals are not violations: " + silent.Failure);

            // 켜진 조건 안의 위반은 사전 검사가 말하지 않고 기록 검사가 실패시킨다. 모두 최신인 다음 빌드도 같은 위반으로 실패한다.
            string conditional = Write("Gamma/Private/GammaConditional.cpp",
                "#if defined(__clang__)\n#include \"../../Alpha/Public/Alpha/Alpha.h\"\n#endif\nint GammaLink() noexcept { return AlphaValue(); }\n");
            NativeBuildRequest conditionalRequest = Request(Modules(betaGroup, gammaGroup, gammaSource: conditional), "out-conditional");
            const string Hidden = "Gamma/Private/GammaConditional.cpp: includes";
            NativeBuildResult recorded = await builder.BuildAsync(conditionalRequest);
            Check(!recorded.Succeeded && recorded.ExecutedActions != 0 && recorded.Failure!.Contains(Hidden, StringComparison.Ordinal),
                "a violation inside an enabled condition is found by the dependency records: " + recorded.Failure);
            NativeBuildResult again = await builder.BuildAsync(conditionalRequest);
            Check(!again.Succeeded && again.ExecutedActions == 0 && again.Failure!.Contains(Hidden, StringComparison.Ordinal),
                $"an up-to-date build still reports the recorded violation ({again.ExecutedActions} actions ran): " + again.Failure);

            // 컴파일 오류가 있는 빌드도 끝난 소스의 위반을 함께 알린다.
            string broken = Write("Beta/Private/BetaBroken.cpp", "int BetaLink() noexcept { return UnknownName(); }\n");
            NativeBuildResult both = await builder.BuildAsync(Request(Modules(betaGroup, gammaGroup, gammaSource: conditional, betaSource: broken), "out-both"));
            Check(!both.Succeeded && both.Failure!.Contains("UnknownName", StringComparison.Ordinal) && both.Failure.Contains(Hidden, StringComparison.Ordinal),
                "a failed build reports the compile error and the violations of the finished sources: " + both.Failure);

            // 증분: 위반인 소스를 고치면 그 소스만 다시 컴파일하고 통과하며 보고 파일이 없어진다. 최신인 소스는 사전 검사가 보지 않는다.
            string edited = Write("Gamma/Private/GammaEdited.cpp", "#include <Gamma/Gamma.h>\nint GammaLink() noexcept { return GammaValue(); }\n");
            NativeBuildRequest editedRequest = Request(Modules(betaGroup, gammaGroup, gammaSource: edited), "out-edited");
            Check((await builder.BuildAsync(editedRequest)).Succeeded, "the first build of the edited source passes");
            Write("Gamma/Private/GammaEdited.cpp", "#include \"GammaMiddle.h\"\nint GammaLink() noexcept { return AlphaValue(); }\n");
            NativeBuildResult stale = await builder.BuildAsync(editedRequest);
            Check(!stale.Succeeded && stale.ExecutedActions == 0 && stale.Failure!.Contains("Gamma/Private/GammaEdited.cpp: includes", StringComparison.Ordinal),
                $"an edited source is checked before it is compiled ({stale.ExecutedActions} actions ran): " + stale.Failure);
            Write("Gamma/Private/GammaEdited.cpp", "#include <Gamma/Gamma.h>\nint GammaLink() noexcept { return GammaValue() + 1; }\n");
            NativeBuildResult repaired = await builder.BuildAsync(editedRequest);
            Check(repaired.Succeeded && !File.Exists(Path.Combine(fixture, "out-edited", IncludeOwnership.ReportFileName)) &&
                repaired.Actions.Count(action => action.Kind == "Compile" && action.Executed) == 1,
                "the repaired source is the only one compiled and the report is gone: " + repaired.Failure);
            NativeBuildResult idle = await builder.BuildAsync(editedRequest);
            Check(idle.Succeeded && idle.ExecutedActions == 0, "an unchanged build runs nothing: " + idle.Failure);

            // 위반이면 컴파일이 아닌 액션도 실행하지 않는다: 관계없는 모듈의 낡은 archive를 두고 위반을 넣는다.
            string[] archives = [.. idle.Actions.Where(action => action.Module == "Delta" && action.Kind is not ("Compile" or "Pch")).Select(action => action.OutputPath)];
            Check(archives.Length != 0, "the fixture has a Delta library");
            Array.ForEach(archives, File.Delete);
            Write("Gamma/Private/GammaEdited.cpp", "#include \"GammaMiddle.h\"\nint GammaLink() noexcept { return AlphaValue(); }\n");
            NativeBuildResult halted = await builder.BuildAsync(editedRequest);
            Check(!halted.Succeeded && halted.ExecutedActions == 0 && !archives.Any(File.Exists),
                $"no action runs after a violation was found ({halted.ExecutedActions} actions ran)");

            // 고른 액션의 소스만 본다. 취소는 검사를 멈춘다.
            NativeBuildRequest direct = Request(Modules(betaGroup, gammaGroup, gammaSource: chained), "out-direct");
            NativePlan directPlan = ActionGraph.Create(direct);
            IncludePreflight Preflight() => new(direct, directPlan.Actions, new IncludeOwnership(direct, directPlan.Actions),
                new BuildInputs(direct.RootDirectory, direct.OutputDirectory, direct.Toolchain, directPlan));
            Check(Preflight().Run().Count == 1 && Preflight().Run(action => action.Module == "Gamma").Count == 1 && Preflight().Run(action => action.Module != "Gamma").Count == 0,
                "the preflight looks only at the selected actions");
            bool cancelled = false;
            try
            {
                Preflight().Run(cancellationToken: new CancellationToken(true));
            }
            catch (OperationCanceledException)
            {
                cancelled = true;
            }

            Check(cancelled, "the preflight observes cancellation");

            // PCH에 든 헤더는 소스가 직접 include해도 위반이 아니다(기록 검사와 같다). PCH를 끄면 같은 소스가 위반이다.
            Write("Alpha/Public/Alpha/AlphaPch.h", "#pragma once\n#include <Alpha/Alpha.h>\n");
            string pchTest = Write("Gamma/Tests/GammaPchTests.cpp", "#include <Alpha/Alpha.h>\nint GammaTest() noexcept { return AlphaValue(); }\n");
            NativeModuleInput[] pchModules = [.. Modules(betaGroup, gammaGroup with { Modules = [], Internals = null }).Select(module => module.Name switch
            {
                "Alpha" => module with { SharedPchHeader = "Alpha/AlphaPch.h" },
                "Runner" => module with { Sources = [main, betaTest, betaTestTwo, pchTest], Unity = UnityMode.Off },
                _ => module
            })];
            NativeBuildResult precompiled = await builder.BuildAsync(Request(pchModules, "out-pch") with { Pch = true });
            Check(precompiled.Succeeded && precompiled.PchActions != 0, $"a header in the PCH is not a violation ({precompiled.PchActions} PCH actions): " + precompiled.Failure);
            NativeBuildResult textual = await builder.BuildAsync(Request(pchModules, "out-no-pch") with { Pch = false });
            Check(!textual.Succeeded && textual.ExecutedActions == 0 && textual.Failure!.Contains("Gamma/Tests/GammaPchTests.cpp: includes", StringComparison.Ordinal),
                "the same include is a violation without the PCH: " + textual.Failure);

            // 계획만 세워도 같은 문구로 실패한다. compile DB는 남고, 고치면 통과하며 보고 파일이 사라진다.
            NativeBuildResult planned = await builder.BuildAsync(Request(Modules(betaGroup, gammaGroup, gammaSource: chained), "out-plan") with { PlanOnly = true });
            string planReport = Path.Combine(fixture, "out-plan", IncludeOwnership.ReportFileName);
            Check(!planned.Succeeded && planned.PlanOnly && planned.ExecutedActions == 0 &&
                planned.Failure!.Contains("Include ownership check failed", StringComparison.Ordinal) &&
                planned.Failure.Contains("Gamma/Private/GammaChain.cpp: includes", StringComparison.Ordinal) && File.Exists(planReport),
                "a plan-only run fails with the violation: " + planned.Failure);
            Check(File.Exists(planned.CompilationDatabasePath), "a failed plan still writes the compilation database");
            NativeBuildResult replanned = await builder.BuildAsync(Request(Modules(betaGroup, gammaGroup), "out-plan") with { PlanOnly = true });
            Check(replanned.Succeeded && replanned.PlanOnly && replanned.Failure is null && !File.Exists(planReport),
                "a plan without violations succeeds and removes the old report: " + replanned.Failure);
            pass("include ownership: certain violations stop the build before compilation; the records find the rest");
        }

        // 쓰지 않는 공개 의존: Beta의 공개 헤더 검사 기록에 Alpha 헤더가 없다(Beta에는 공개 헤더가 없고 검사 모듈은 Gamma 헤더 하나를 include한다).
        string check = Write("Checks/BetaCheck.cpp", "#include <Gamma/Gamma.h>\nint BetaCheck() noexcept { return 0; }\n");
        NativeModuleInput[] checkedModules =
        [
            .. Modules(betaGroup, gammaGroup),
            new() { Name = "BetaHeaderCheck", ModuleDirectory = Folder("Checks"), Sources = [check], PublicDependencies = ["Beta", "Gamma"], PublicHeaderCheckOf = "Beta" }
        ];
        NativeBuildResult notice = await builder.BuildAsync(Request(checkedModules, "out-unused") with { Targets = ["Runner", "BetaHeaderCheck"] });
        Check(notice.Succeeded && notice.Notices.Any(line => line.Contains("Unused public dependencies", StringComparison.Ordinal) &&
            line.Contains("Beta: Alpha", StringComparison.Ordinal)), "the public header check record reports unused public dependencies: " +
            notice.Failure + " | " + string.Join(" | ", notice.Notices));
        pass("include ownership: unused public dependencies are reported from the public header check records");
    }

    private static void CheckDirectives()
    {
        IncludeDirective[] found = IncludeDirectives.Read("#pragma once\r\n#include <A/A.h>\r\n  #  include \"b.h\" // #include <No.h>\r\n#include NAME\n" +
            "#if X\n#ifdef Y\n#include <C.h>\n#endif\n#include <D.h>\n#else\n#include <E.h>\n#endif\n/* #include <No.h>\n#include <No.h> */ #include <F.h>\n" +
            "const char* text = \"#include <No.h>\";\n#include <>\n#include_next <No.h>\n#endif\n#include <G.h>");
        IncludeDirective[] expected = [new("A/A.h", false, false), new("b.h", true, false), new("C.h", false, true), new("D.h", false, true), new("E.h", false, true),
            new("F.h", false, false), new("G.h", false, false)];
        Check(found.SequenceEqual(expected), "include directives: " + string.Join(", ", found));
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
