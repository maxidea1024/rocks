using System.Diagnostics;
using System.Reflection;
using System.Text.Json;
using Rocks.Build;
using Rocks.Tooling.Common;

if (args.Contains("--fake-child"))
{
    await Task.Delay(Timeout.InfiniteTimeSpan);
    return 0;
}

// response file 시험: Windows가 이 프로세스에 넘긴 명령줄(GetCommandLineW)의 길이를 출력한다.
if (args.Length != 0 && args[0] == "--print-command-line")
{
    Console.WriteLine(CommandLineProbe.Length().ToString(System.Globalization.CultureInfo.InvariantCulture));
    return 0;
}

if (args.Contains("--fake-compiler"))
{
    string marker = args[Array.IndexOf(args, "--fake-compiler") + 1];
    var start = new ProcessStartInfo("dotnet") { UseShellExecute = false, CreateNoWindow = true };
    start.ArgumentList.Add(Assembly.GetExecutingAssembly().Location);
    start.ArgumentList.Add("--fake-child");
    using var child = Process.Start(start)!;
    File.WriteAllText(marker, child.Id.ToString(System.Globalization.CultureInfo.InvariantCulture));
    await Task.Delay(Timeout.InfiniteTimeSpan);
    return 0;
}

// 옛 소스로 만든 DLL로는 시험하지 않는다.
if (SourceFreshness.StaleMessage(AppContext.BaseDirectory, "Programs/Rocks.Build.Tests") is { } stale)
{
    Console.Error.WriteLine(stale);
    return 2;
}

string root = Path.Combine(Path.GetTempPath(), "Rocks Native Tests 한글 " + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(root);
int passed = 0;
bool allPassed = false;
try
{
    var toolchain = await NativeToolchains.DiscoverAsync();
    string sdk = Path.Combine(root, "sdk.identity");
    File.WriteAllText(sdk, "fixture SDK 1");
    // 실제 compiler/linker는 사용한다. SDK 변형은 작은 독립 입력으로 주입해 key 계약을 검사한다.
    toolchain = toolchain with { FingerprintPaths = [sdk] };
    string include = Directory.CreateDirectory(Path.Combine(root, "engine", "include")).FullName;
    string engine = Directory.CreateDirectory(Path.Combine(root, "engine", "src")).FullName;
    string game = Directory.CreateDirectory(Path.Combine(root, "game")).FullName;
    string publicHeader = Path.Combine(include, "api.h");
    string privateHeader = Path.Combine(engine, "private.h");
    string librarySource = Path.Combine(engine, "library.cpp");
    string gameSource = Path.Combine(game, "main.cpp");
    File.WriteAllText(publicHeader, "#pragma once\nint Answer() noexcept;\n");
    File.WriteAllText(privateHeader, "#pragma once\n#define ANSWER 7\n");
    const string libraryText = "#include \"api.h\"\n#include \"private.h\"\nint Answer() noexcept { return ANSWER; }\n";
    File.WriteAllText(librarySource, libraryText);
    File.WriteAllText(gameSource, "#include \"api.h\"\nint main() { return Answer() == 7 ? 0 : 9; }\n");
    var modules = new NativeModuleInput[]
    {
        new() { Name = "Headers", PublicIncludeDirectories = [include] },
        new() { Name = "Engine", Sources = [librarySource], PublicDependencies = ["Headers"] },
        new() { Name = "Game", Kind = NativeModuleKind.Executable, Sources = [gameSource], PublicDependencies = ["Engine"] }
    };
    var request = new NativeBuildRequest
    {
        RootDirectory = root,
        OutputDirectory = Path.Combine(root, "out"),
        Toolchain = toolchain,
        Modules = modules,
        Targets = ["Game"],
        MaxParallelism = 4
    };
    var builder = new NativeBuildEngine();
    async Task<NativeBuildResult> Build(NativeBuildRequest? input = null)
    {
        var value = await builder.BuildAsync(input ?? request);
        if (!value.Succeeded)
        {
            throw new InvalidOperationException(value.Failure + "\n" + string.Join("\n", value.Actions.Select(action => action.StdOut + action.StdErr)));
        }

        return value;
    }

    void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    void Pass(string name)
    {
        ++passed;
        Console.WriteLine("PASS " + name);
    }

    // 저장소 루트다(--root, 없으면 현재 디렉터리부터 위로 Rocks.proj와 Build/Build.version이 있는 곳). 게임 템플릿·엔진 버전 파일·엔진
    // 헤더처럼 저장소 파일을 보는 시험이 쓴다. 찾지 못하면 그 확인만 건너뛴다.
    string? repository = args.Contains("--root") ? Path.GetFullPath(args[Array.IndexOf(args, "--root") + 1]) : null;
    for (var candidate = new DirectoryInfo(Directory.GetCurrentDirectory()); repository is null && candidate is not null; candidate = candidate.Parent)
    {
        if (File.Exists(Path.Combine(candidate.FullName, "Rocks.proj")) && File.Exists(EngineVersion.PathIn(candidate.FullName)))
        {
            repository = candidate.FullName;
        }
    }

    // --group <이름>: 고친 묶음 하나만 돌린다(반복 확인용이다 — 전체 실행은 옵션 없이 한다). 요청과 임시 루트(windows-headers는 저장소
    // 루트도)만 쓰는 독립 묶음만 고를 수 있다. 예: dotnet run --project Programs/Rocks.Build.Tests -- --root . --group pch
    // core는 다른 묶음에 들지 않은 시험이다. core와 나머지 묶음을 프로세스마다 하나씩 함께 돌리면 전체 실행과 같은 시험을 더 빨리 마친다.
    bool coreOnly = false;
    if (args.Contains("--group"))
    {
        string group = args[Array.IndexOf(args, "--group") + 1];
        switch (group)
        {
            case "core":
                coreOnly = true;
                break;
            case "dependency":
                await DependencyTests.RunAsync(request, root, Pass);
                DependencyScopeTests.Run(request, root, Pass);
                RedistributableFilesTests.Run(request, root, Pass);
                break;
            case "host-tools":
                HostToolsTests.Run(root, Pass);
                break;
            case "metadata-front-end":
                await MetadataFrontEndTests.RunAsync(root, Pass);
                break;
            case "step-records":
                StepRecordTests.Run(root, Pass);
                break;
            case "file-identity":
                FileIdentityTests.Run(root, Pass);
                break;
            case "action-limits":
                await ActionTimeLimitTests.RunAsync(request, root);
                Pass("action time limits");
                break;
            case "unity":
                await UnityTests.RunAsync(request, root, Pass);
                break;
            case "workspace":
                await WorkspaceIndependenceTests.RunAsync(request, root, Pass);
                break;
            case "compile-store":
                await CompileStoreTests.RunAsync(request, root, Pass);
                break;
            case "pch":
                await PchTests.RunAsync(request, root, Pass);
                break;
            case "dynamic":
                await DynamicModuleTests.RunAsync(request, root);
                Pass("dynamic modules");
                break;
            case "module-table":
                await ModuleTableTests.RunAsync(request, root);
                await ReflectionSourceTests.RunAsync(request, root);
                Pass("module table and reflection sources");
                break;
            case "modular":
                await ModularLinkTests.RunAsync(request, root, Pass);
                await ModularManifestTests.RunAsync(request, root, Pass);
                break;
            case "buildinfo":
                await BuildInfoTests.RunAsync(request, root, Pass);
                break;
            case "plan-reuse":
                PlanReuseTests.Run(request, root, Pass);
                break;
            case "ispc":
                await IspcTests.RunAsync(request, root, Pass);
                break;
            case "plugins":
                await PluginModuleLinkTests.RunAsync(request, root, Pass);
                break;
            case "ownership":
                await IncludeOwnershipTests.RunAsync(request, root, Pass);
                break;
            case "action-order":
                await ActionOrderTests.RunAsync(request, root, Pass);
                break;
            case "record-checkpoints":
                await RecordCheckpointTests.RunAsync(request, root, Pass);
                break;
            case "include-check":
                await IncludeCheckTests.RunAsync(request, root, Pass);
                break;
            case "module-reuse":
                await ModuleReuseTests.RunAsync(request, root, Pass);
                break;
            case "publish":
                await ExecutorCleanupTests.RunAsync(request, root);
                Pass("action output publishing, cleanup and cancellation");
                break;
            case "c-language":
                ObjectiveCppTests.Run(request, root);
                await CLanguageTests.RunAsync(request, root);
                Pass("C and Objective-C++ translation units");
                break;
            case "target-kinds":
                await TargetKindTests.RunAsync(request, root, repository, Pass);
                ModuleTypeTests.Run(request, Pass);
                EngineRuntimeModuleTests.Run(Pass);
                break;
            case "descriptors":
                CompanionTargetTests.Run();
                PrerequisiteTargetTests.Run();
                DescriptorTests.Run(root, repository);
                Pass("project and plugin descriptors parse strictly and resolve plugins");
                break;
            case "unity-profile":
                await UnityProfileTests.RunAsync(request, root, Pass);
                break;
            case "windows-headers":
                await WindowsHeaderPairTests.RunAsync(request, root, repository, Pass);
                break;
            case "ide-plan":
                await IdePlanTests.RunAsync(request, root, Pass);
                break;
            case "project-files":
                await RepositoryProjectFilesTests.RunAsync(request, root, repository, Pass);
                break;
            case "windows-environment":
                await WindowsEnvironmentTests.RunAsync(Pass);
                break;
            case "android-package":
                await AndroidPackageTests.RunAsync(request);
                Pass("Android APK executables");
                break;
            case "ios-package":
                await IosPackageTests.RunAsync(request);
                Pass("iOS app bundle executables");
                break;
            default:
                throw new ArgumentException(
                    $"Unknown test group '{group}'. Groups: core, dependency, step-records, file-identity, action-limits, unity, pch, workspace, compile-store, dynamic, module-table, modular, buildinfo, plan-reuse, ispc, plugins, ownership, action-order, record-checkpoints, include-check, module-reuse, publish, c-language, target-kinds, descriptors, unity-profile, windows-headers, ide-plan, project-files, windows-environment, android-package, ios-package.");
        }

        if (!coreOnly)
        {
            Console.WriteLine($"Native build regression groups ({group} only): {passed}, failed: 0");
            allPassed = true;
            return 0;
        }
    }

    await PlatformSelectionTests.RunAsync(request, root);
    Pass("platform routing rejects unknown and mismatched targets");

    HostToolsTests.Run(root, Pass);

    await MetadataFrontEndTests.RunAsync(root, Pass);

    DescriptorTests.Run(root, repository);
    Pass("project and plugin descriptors parse strictly and resolve plugins");

    CompanionTargetTests.Run();
    Pass("companion targets merge program modules and reject invalid companions");

    PrerequisiteTargetTests.Run();
    Pass("prerequisite targets keep their own rules, build first and once, skip unmatched and Release shipping builds, and reject invalid lists");

    EngineVersionTests.Run(root, repository);
    Pass(repository is null
        ? "engine version file parses strictly, project link predicate (repository checks skipped)"
        : "engine version file parses strictly, project link predicate, repository file canonical and template engineVersion matches");

    await ExecutorCleanupTests.RunAsync(request, root);
    Pass("cleanup failures preserve diagnostics, cancellation, and cache safety");

    await ActionDurationTests.RunAsync(request, root);
    Pass("action durations are recorded for executed actions, zero for cached ones, and stay out of action keys");

    foreach (int invalidJobs in new[] { 0, ProcessRunner.MaximumConcurrentProcesses + 1 })
    {
        string invalidOutput = Path.Combine(root, "invalid-jobs-" + invalidJobs);
        try
        {
            await builder.BuildAsync(request with { MaxParallelism = invalidJobs, OutputDirectory = invalidOutput });
            throw new InvalidOperationException("Invalid parallelism accepted.");
        }
        catch (ArgumentOutOfRangeException error)
        {
            Check(error.ParamName == "MaxParallelism" && !Directory.Exists(invalidOutput),
                "Invalid parallelism must fail before creating build output.");
        }
    }

    Pass("invalid process parallelism rejected before output creation");

    var cold = await Build();
    Check(cold.ExecutedActions == 4 && !cold.ModuleOutputs.ContainsKey("Headers"), "Cold build/header-only count");
    var run = await ProcessRunner.RunAsync(new(cold.ModuleOutputs["Game"], [], root, toolchain.Environment));
    Check(run.ExitCode == 0, "Built executable behavior");
    Pass("actual compiler/archive/link and header-only transitive includes");

    var warm = await Build();
    Check(warm.ExecutedActions == 0 && warm.SkippedActions == 4, "No-op must execute zero actions");
    Check(cold.Actions.All(action => action.DurationMilliseconds >= 0) && warm.Actions.All(action => action.DurationMilliseconds == 0),
        "Cached actions must report zero duration");
    Pass("no-op output validation");

    using var compileCommands = JsonDocument.Parse(File.ReadAllText(cold.CompilationDatabasePath));
    string gameObject = compileCommands.RootElement.EnumerateArray()
        .First(value => value.GetProperty("file").GetString() == gameSource).GetProperty("output").GetString()!;
    string objectBeforeComment = Hashing.Sha256File(gameObject);
    File.AppendAllText(gameSource, "// game-only comment\n");
    var commentChanged = await Build();
    bool objectChanged = Hashing.Sha256File(gameObject) != objectBeforeComment;
    var commentCompile = commentChanged.Actions.Single(action => action.Module == "Game" && action.Kind == "Compile");
    var commentLink = commentChanged.Actions.Single(action => action.Module == "Game" && action.Kind == "Link");
    Check(commentCompile.Executed && commentLink.Executed == objectChanged &&
        commentChanged.Actions.All(action => action.Module != "Engine" || !action.Executed),
        $"Comment edit must compile Game, skip Engine, and link iff object bytes changed; objectChanged={objectChanged}, " +
        string.Join(", ", commentChanged.Actions.Select(action => $"{action.Id}:executed={action.Executed}")));
    Pass($"comment edit objectChanged={objectChanged}, linkExecuted={commentLink.Executed}");

    string objectBeforeCode = Hashing.Sha256File(gameObject);
    File.AppendAllText(gameSource, "int RocksBuildGameMarker() noexcept { return 123; }\n");
    var gameChanged = await Build();
    Check(Hashing.Sha256File(gameObject) != objectBeforeCode, "Semantic game edit did not change object contents");
    Check(gameChanged.Actions.All(action => action.Module != "Engine" || !action.Executed), "Game change rebuilt Engine");
    Check(gameChanged.ExecutedActions == 2 &&
        gameChanged.Actions.Any(action => action.Module == "Game" && action.Kind == "Compile" && action.Executed) &&
        gameChanged.Actions.Any(action => action.Module == "Game" && action.Kind == "Link" && action.Executed),
        "Semantic game change should compile/link only Game; " +
        string.Join(", ", gameChanged.Actions.Select(action => $"{action.Id}:executed={action.Executed}")));
    Pass("game changes execute zero engine actions");

    File.AppendAllText(privateHeader, "// private header changed\n");
    var headerChanged = await Build();
    Check(headerChanged.Actions.Any(action => action.Module == "Engine" && action.Kind == "Compile" && action.Executed), "Private header change missed");
    Check(headerChanged.Actions.All(action => action.Module != "Game" || action.Kind != "Compile" || !action.Executed), "Private header leaked to Game compilation");
    Pass("private header invalidation with private boundary");

    // 아무도 찾지 않는 이름이다. 헤더 이름 목록으로 보는 방식은 그 폴더를 보는 번역 단위를 모두 다시 컴파일하고, 정밀 include 검증(Docs/Design/BuildReuse
    // 10장)을 켜면 하나도 다시 컴파일하지 않는다.
    int consumers = NativeIncludeChecks.FromEnvironment() == NativeIncludeCheck.On ? 0 : 2;
    string optional = Path.Combine(include, "new_optional.h");
    File.WriteAllText(optional, "#pragma once\n");
    var addedHeader = await Build();
    Check(addedHeader.Actions.Count(action => action.Kind == "Compile" && action.Executed) == consumers, "Added optional header recompiled the wrong consumers");
    File.Delete(optional);
    var deletedHeader = await Build();
    Check(deletedHeader.Actions.Count(action => action.Kind == "Compile" && action.Executed) == consumers, "Deleted optional header recompiled the wrong consumers");
    Pass("header directory membership invalidation");

    var database = JsonDocument.Parse(File.ReadAllText(cold.CompilationDatabasePath));
    string objectFile = database.RootElement.EnumerateArray().First(value => value.GetProperty("file").GetString() == librarySource).GetProperty("output").GetString()!;
    File.AppendAllText(objectFile, "corrupt");
    var modifiedOutput = await Build();
    Check(modifiedOutput.Actions.Any(action => action.Module == "Engine" && action.Kind == "Compile" && action.Executed), "Modified object accepted as hit");
    File.Delete(cold.ModuleOutputs["Engine"]);
    var missingOutput = await Build();
    Check(missingOutput.Actions.Any(action => action.Module == "Engine" && action.Kind == "Archive" && action.Executed), "Missing archive accepted as hit");
    Pass("modified and missing output invalidation");

    string oldExe = Hashing.Sha256File(cold.ModuleOutputs["Game"]);
    string oldLibrary = Hashing.Sha256File(cold.ModuleOutputs["Engine"]);
    File.WriteAllText(librarySource, "#error deliberate compile failure\n");
    var failed = await builder.BuildAsync(request);
    Check(!failed.Succeeded && failed.Actions.Any(action => action.Executed && action.ExitCode != 0), "Compiler failure reported success");
    Check(Hashing.Sha256File(cold.ModuleOutputs["Game"]) == oldExe && Hashing.Sha256File(cold.ModuleOutputs["Engine"]) == oldLibrary, "Failure replaced prior output");
    Check(!Directory.EnumerateFileSystemEntries(Path.Combine(request.OutputDirectory, ".native-tmp")).Any(), "Temporary output retained");
    File.WriteAllText(librarySource, libraryText);
    await Build();
    Pass("compiler failure preserves published outputs and retry");

    File.WriteAllText(sdk, "fixture SDK 2");
    var changedSdk = await Build();
    Check(changedSdk.ExecutedActions == 4, "SDK content change missed");
    var changedFlags = await Build(request with { ContextFingerprint = "target/ABI revision 2" });
    Check(changedFlags.ExecutedActions == 4, "Context fingerprint change missed");
    Pass("SDK content and target context invalidate actions");

    var parallelRequest = request with { OutputDirectory = Path.Combine(root, "parallel") };
    var both = await Task.WhenAll(builder.BuildAsync(parallelRequest), builder.BuildAsync(parallelRequest));
    Check(both.All(value => value.Succeeded) && both.Sum(value => value.ExecutedActions) == 4, "Concurrent output writers duplicated work or failed");
    Pass("same-output concurrent lock and atomic cache");

    try
    {
        await builder.BuildAsync(request with { Modules = [new() { Name = "A", PublicDependencies = ["B"] }, new() { Name = "B", PublicDependencies = ["A"] }], Targets = ["A"] });
        throw new InvalidOperationException("Cycle accepted");
    }
    catch (ArgumentException) { }

    Pass("module cycle rejection");

    foreach (var badRequest in new[]
    {
        request with { OutputDirectory = root },
        request with { Modules = [modules[0], modules[1] with { AdditionalCompileArguments = ["/WX-"] }, modules[2]] },
        request with { Modules = [modules[0], modules[1] with { Sources = [librarySource, librarySource] }, modules[2]] },
        request with { Modules = [new() { Name = "CON" }], Targets = ["CON"] }
    })
    {
        try
        {
            await builder.BuildAsync(badRequest);
            throw new InvalidOperationException("Invalid input accepted");
        }
        catch (ArgumentException) { }
    }

    Pass("invalid output, warning downgrade, duplicate source and reserved module rejected");

    string generated = Directory.CreateDirectory(Path.Combine(root, "out", "Generated")).FullName;
    string generatedHeader = Path.Combine(generated, "generated.h");
    File.WriteAllText(generatedHeader, "#pragma once\n");
    File.AppendAllText(gameSource, "#include \"generated.h\"\n");
    var rootIncludeRequest = request with { Modules = [modules[0], modules[1], modules[2] with { PrivateIncludeDirectories = [root, generated] }] };
    await Build(rootIncludeRequest);
    File.AppendAllText(generatedHeader, "// explicit generated input changed\n");
    var generatedChanged = await Build(rootIncludeRequest);
    Check(generatedChanged.Actions.Any(action => action.Module == "Game" && action.Kind == "Compile" && action.Executed), "Explicit Generated input excluded");
    Check((await Build(rootIncludeRequest)).ExecutedActions == 0, "Repo-root include rescanned transient outputs");
    File.WriteAllText(gameSource, "#include \"api.h\"\nint main() { return Answer() == 7 ? 0 : 9; }\n");
    Pass("repository root include excludes transient outputs but retains declared Generated input");

    var release = await Build(request with { Configuration = NativeConfiguration.Release, OutputDirectory = Path.Combine(root, "release") });
    Check((await ProcessRunner.RunAsync(new(release.ModuleOutputs["Game"], [], root, toolchain.Environment))).ExitCode == 0, "Release executable failed");
    var asan = await Build(request with { Configuration = NativeConfiguration.Asan, OutputDirectory = Path.Combine(root, "asan") });
    var asanRun = await ProcessRunner.RunAsync(new(asan.ModuleOutputs["Game"], [], root, toolchain.Environment));
    Check(asanRun.ExitCode == 0, "ASan executable failed: " + asanRun.StdErr);
    Pass("Release and ASan compiler/link/runtime deployment");

    await BuildConfigurationTests.RunAsync(request, root);
    Pass("build configurations, ThinLTO, and per-module optimization overrides");

    SystemLibraryTests.Run(request);
    Pass("system libraries and Apple frameworks: platform link form, propagation, validation");

    WindowsSubsystemTests.Run(request);
    Pass("Windows subsystem and PDB alternate path link arguments, validation");

    await GeneratedSourceTests.RunAsync(request, root);
    Pass("generated sources: written under <out>/GeneratedSources, linked, incremental, name and content validation");

    // 긴 명령줄의 response file과 드라이브 루트 경로 포함 판정. 하위 묶음마다 PASS를 센다.
    await ResponseFileTests.RunAsync(request, root, Pass);
    await DirectoryPathTests.RunAsync(request, root, Pass);
    ReflectionHeaderScanTests.Run(root, Pass);

    // --group으로 하나씩 고를 수 있는 묶음이다. 여기에 더하는 시험은 위의 switch에도 더한다(core가 건너뛴다).
    if (!coreOnly)
    {
        ObjectiveCppTests.Run(request, root);
        Pass("Objective-C++ (.mm) translation units: language, ARC-off flags, Apple-only validation");

        await AndroidPackageTests.RunAsync(request);
        Pass("Android APK executables: validation, shared library link, APK define");

        await IosPackageTests.RunAsync(request);
        Pass("iOS app bundle executables: validation");

        await CLanguageTests.RunAsync(request, root);
        Pass("C17 translation units: C++ flag golden, C profile, real build, included .c invalidation");

        await ModuleTableTests.RunAsync(request, root);
        Pass("module table: rows in dependency order without exempt modules, ROCKS_MODULE_NAME, missing entry link error, case collisions, reserved macro");

        await DynamicModuleTests.RunAsync(request, root);
        Pass("dynamic modules: monolithic link and module table rows, no include path, back edge allowed, incremental, validation");

        await PluginModuleLinkTests.RunAsync(request, root, Pass);

        // 정밀 헤더 의존(UB0): depfile 파서, 2단 key, 의존 기록, compile identity, 출력 검증 memo. 하위 묶음마다 PASS를 센다.
        await DependencyTests.RunAsync(request, root, Pass);
        DependencyScopeTests.Run(request, root, Pass);
        RedistributableFilesTests.Run(request, root, Pass);
        StepRecordTests.Run(root, Pass);
        FileIdentityTests.Run(root, Pass);
        await ActionTimeLimitTests.RunAsync(request, root);
        Pass("link actions get a longer time limit and a timeout fails the action by name");
        await ModularLinkTests.RunAsync(request, root, Pass);
        await ModularManifestTests.RunAsync(request, root, Pass);
        PlanReuseTests.Run(request, root, Pass);
        await IncludeOwnershipTests.RunAsync(request, root, Pass);
        await ActionOrderTests.RunAsync(request, root, Pass);
        await RecordCheckpointTests.RunAsync(request, root, Pass);
        await IncludeCheckTests.RunAsync(request, root, Pass);
        await ModuleReuseTests.RunAsync(request, root, Pass);
        await TargetKindTests.RunAsync(request, root, repository, Pass);
        ModuleTypeTests.Run(request, Pass);
        EngineRuntimeModuleTests.Run(Pass);

        // 유니티 묶기(UB1): 구성 결정성, include 앞 #define 판정, 실제 빌드(__FILE__·제외·논리 명령·변형 디렉터리·정리), 리플렉션 생성 소스 묶기.
        await UnityTests.RunAsync(request, root, Pass);

        // 정의 헤더·모듈 PCH·작업 파일 분리(UB4). 하위 묶음마다 PASS를 센다.
        await PchTests.RunAsync(request, root, Pass);

        // 작업 사본의 자리에 기대지 않는 object(Docs/Design/BuildReuse 3.4.1절). 하위 묶음마다 PASS를 센다.
        await WorkspaceIndependenceTests.RunAsync(request, root, Pass);

        // 공유 컴파일 결과 저장소(Docs/Design/BuildReuse 3장). 하위 묶음마다 PASS를 센다.
        await CompileStoreTests.RunAsync(request, root, Pass);

        // IDE 계획 모드와 IntelliSense 모델(Docs/Design/ProjectFiles.ko.md PJ0). 하위 묶음마다 PASS를 센다.
        await IdePlanTests.RunAsync(request, root, Pass);
        await RepositoryProjectFilesTests.RunAsync(request, root, repository, Pass);

        await WindowsHeaderPairTests.RunAsync(request, root, repository, Pass);
        await WindowsEnvironmentTests.RunAsync(Pass);

        // 묶음 크기 실측(unity-profile)의 조합·프로세스 계측·행 계산.
        await UnityProfileTests.RunAsync(request, root, Pass);

        await ReflectionSourceTests.RunAsync(request, root);
        Pass("reflection generated sources: source-less module archive, registration through the declaration, entry module and module types marker, incremental, validation");

        // 빌드 주입 상수(B7): 툴체인 지문·도구 빌드 ID·환경 위생·FP 인자 거부·입력 열거 정리. 하위 묶음마다 PASS를 센다.
        await BuildInfoTests.RunAsync(request, root, Pass);

        // ISPC 원본(Docs/Design/BuildTargets 3.12절 BS12): 계획 모양·검증·탐색·실제 빌드·증분·생성 헤더 결정성·도구 빌드 ID.
        await IspcTests.RunAsync(request, root, Pass);
    }

    string marker = Path.Combine(root, "child.pid");
    string dotnet = NativeEnvironment.FindExecutable("dotnet", toolchain.Environment);
    var fakeToolchain = toolchain with { CompilerPath = dotnet, CompileArguments = [Assembly.GetExecutingAssembly().Location, "--fake-compiler", marker] };
    var cancellationRequest = request with { Toolchain = fakeToolchain, OutputDirectory = Path.Combine(root, "cancel"), Targets = ["Engine"], MaxParallelism = 1 };
    using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(20));
    Task<NativeBuildResult> cancelling = builder.BuildAsync(cancellationRequest, cancellation.Token);
    // 가짜 compiler가 marker를 쓰는 중이면(파일은 있지만 쓰기 handle이 열려 있거나 내용이 비어 있으면) 다시 읽는다.
    int childId = 0;
    while (true)
    {
        cancellation.Token.ThrowIfCancellationRequested();
        try
        {
            if (File.Exists(marker) && int.TryParse(File.ReadAllText(marker), System.Globalization.NumberStyles.None,
                    System.Globalization.CultureInfo.InvariantCulture, out childId) && childId > 0)
            {
                break;
            }
        }
        catch (IOException) { }

        await Task.Delay(10, cancellation.Token);
    }

    cancellation.Cancel();
    try
    {
        await cancelling;
        throw new InvalidOperationException("Cancellation ignored");
    }
    catch (OperationCanceledException) { }

    bool childAlive;
    try
    {
        using var child = Process.GetProcessById(childId);
        // 강제로 끝난 손자는 부모가 먼저 죽어 init(launchd)이 거둘 때까지 프로세스 목록에 남는다(맥에서 약 1ms). 가짜 손자는 스스로 끝나지
        // 않으므로, 죽지 않았으면 기다려도 남아 있다.
        childAlive = !child.WaitForExit(TimeSpan.FromSeconds(5));
    }
    catch (ArgumentException)
    {
        childAlive = false;
    }

    Check(!childAlive, "Cancelled compiler child survived");
    Check(!Directory.EnumerateFileSystemEntries(Path.Combine(cancellationRequest.OutputDirectory, ".native-tmp")).Any(), "Cancelled temporary output retained");
    var afterCancel = await Build(request with { OutputDirectory = cancellationRequest.OutputDirectory });
    Check(afterCancel.ExecutedActions == 4, "Cancelled build published cache state");
    Pass("cancellation kills process tree and releases output ownership");

    Console.WriteLine($"Native build regression groups{(coreOnly ? " (core only)" : "")}: {passed}, failed: 0");
    allPassed = true;
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine(error);
    Console.Error.WriteLine("Fixture retained: " + root);
    return 1;
}
finally
{
    // 작업 시작 시 직접 만든 고유 임시 경로만 정리한다. 실패 시 원인 자료를 보존한다.
    if (allPassed && Directory.Exists(root))
    {
        // 백신이나 색인이 방금 만든 파일을 잠깐 열고 있을 수 있다.
        SharingRetry.Run(root, () => Directory.Delete(root, true));
    }
}
