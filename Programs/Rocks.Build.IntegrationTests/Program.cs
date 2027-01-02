using System.Diagnostics;
using System.Text.Json;
using Rocks.Build;
using Rocks.Build.Cli;
using Rocks.Build.IntegrationTests;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

if (args.Length != 0 && args[0] == "--output-lock-child")
{
    return await OutputInvocationLockTests.ChildAsync(args);
}

// 러너 정상 취소 신호 시험의 러너 자식과 SparksCli 대역이다(RunnerCancelSignalTests — 대역은 gate 환경 변수가 있을 때의 build 호출이다).
if (args.Length == 7 && args[0] == RunnerCancelSignalTests.RunnerChildOption)
{
    return await RunnerCancelSignalTests.RunnerChildAsync(args);
}

if (args.Length != 0 && args[0] == "build" && Environment.GetEnvironmentVariable(RunnerCancelSignalTests.GateVariable) is { Length: > 0 } cancelGate)
{
    return await RunnerCancelSignalTests.ToolStandInAsync(cancelGate);
}

// 옛 소스로 만든 DLL로는 시험하지 않는다.
if (SourceFreshness.StaleMessage(AppContext.BaseDirectory, "Programs/Rocks.Build.IntegrationTests") is { } stale)
{
    Console.Error.WriteLine(stale);
    return 2;
}

// 묶음 규칙 마이크 opt-in만 본다(빠른 확인 — 전체 실행에도 들어 있다).
if (args.Length == 1 && args[0] == "--package-microphone")
{
    PackageMicrophoneTests.Run();
    return 0;
}

// 시험 타깃이 만드는 프로그램의 목록 시험만 본다(빠른 확인 — 전체 실행에도 들어 있다).
if (args.Length == 1 && args[0] == "--test-programs")
{
    TestProgramsTests.Run();
    return 0;
}

// 묶음 문구(앱 이름·권한 창 이유의 번역)만 본다(빠른 확인 — 전체 실행에도 들어 있다).
// 현재 디렉터리가 저장소 루트여야 한다.
if (args.Length == 1 && args[0] == "--package-text")
{
    await PackageTextTests.RunAsync(Path.GetFullPath("."));
    return 0;
}

// Android Java 묶기만 본다(빠른 확인 — 전체 실행에도 들어 있다).
if (args.Length == 1 && args[0] == "--android-java")
{
    await AndroidJavaPackageTests.RunAsync(Path.GetFullPath("."));
    return 0;
}

// Sparks compile action 시험만 본다(빠른 확인 — 전체 실행에도 들어 있다): --sparks-compile [<SparksCli 경로>]. 경로를 주면 실제 도구로도 본다
// (Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절).
if (args.Length is 1 or 2 && args[0] == "--sparks-compile")
{
    await SparksCompileRunnerTests.RunAsync(args.Length == 2 ? args[1] : null);
    return 0;
}

// 셰이더 파라미터 단계 시험의 MetaCompiler 대역이다(ShaderParameterRunnerTests).
if (args.Length == 1 && args[0].StartsWith('@'))
{
    return ShaderParameterRunnerTests.ToolStandIn(args[0][1..]);
}

// 셰이더 파라미터 단계의 인자 넘기기만 본다(빠른 확인 — 전체 실행에도 들어 있다).
if (args.Length == 1 && args[0] == "--shader-parameter-command")
{
    string temporary = Path.Combine(Path.GetTempPath(), "Rocks shader parameters " + Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(temporary);
    try
    {
        await ShaderParameterRunnerTests.RunAsync(await NativeToolchains.DiscoverAsync(), temporary);
        return 0;
    }
    finally
    {
        Directory.Delete(temporary, recursive: true);
    }
}

// SDK 파일 목록 시험만 본다(빠른 확인 — 전체 실행에도 들어 있다).
if (args.Length == 1 && args[0] == "--sdk-inventory")
{
    SdkInventoryTests.Run();
    return 0;
}

// 서드파티 고지 파일을 만드는 조건만 본다(빠른 확인 — 전체 실행에도 들어 있다).
if (args.Length == 1 && args[0] == "--notices")
{
    PublishNoticesTests.Run();
    return 0;
}

if (args.Length == 1 && args[0] == "--platform-path-header")
{
    var native = await NativeToolchains.DiscoverAsync();
    var temporary = Path.Combine(Path.GetTempPath(), "Rocks platform header " + Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(temporary);
    try
    {
        await PlatformPrivateHeaderTests.RunAsync(native, temporary);
        Console.WriteLine("[PASS] platform-private-header-incremental");
        return 0;
    }
    finally
    {
        Directory.Delete(temporary, recursive: true);
    }
}

// Visual Studio 프로젝트 파일 쓰기 시험만 돈다(Docs/Design/ProjectFiles.ko.md 16절 V2–V5). 현재 디렉터리가 저장소 루트여야 한다.
if (args.Length == 1 && args[0] == "--project-files")
{
    await ProjectFilesWriterTests.RunAsync(Path.GetFullPath("."), await NativeToolchains.DiscoverAsync());
    return 0;
}

// 메타데이터 게시(되돌리기 포함)만 시험한다. native 빌드는 하지 않는다.
if (args.Length == 1 && args[0] == "--metadata-publication")
{
    MetadataOutputTransactionTests.Run();
    return 0;
}

// 메타 배치(헤더 찾기·가림 검사) 시험만 돈다.
if (args.Length == 1 && args[0] == "--metadata-layout")
{
    MetadataLayoutTests.Run();
    return 0;
}

// Visual Studio 오류 목록 한 줄의 시험만 돈다(7.1절).
if (args.Length == 1 && args[0] == "--ide-error-line")
{
    IdeErrorLineTests.Run();
    return 0;
}

// Visual Studio NMake 진입점·도구 준비·정리 시험만 돈다(16절 V6·V7·V13·V14). 현재 디렉터리가 저장소 루트여야 한다.
if (args.Length == 1 && args[0] == "--ide-scripts")
{
    await IdeScriptsTests.RunAsync(Path.GetFullPath("."));
    return 0;
}

// 등록부 잠금 경합 시험의 자식이다: 잠금을 쥔 채 HELD를 쓰고, 표준 입력에서 한 줄을 받으면(부모의 gate) 놓는다.
if (args.Length == 2 && args[0] == "--registry-lock-holder")
{
    SdkRegistries.ExclusiveFile(args[1], () =>
    {
        Console.WriteLine("HELD");
        Console.Out.Flush();
        Console.In.ReadLine();
        return 0;
    });
    return 0;
}

// 등록부 교차 프로세스 시험의 자식이다: --registry-writer json|windows <파일 또는 하위 키> <접두> <개수>.
if (args.Length == 5 && args[0] == "--registry-writer")
{
    GameProjectTests.WriteRegistry(args[1], args[2], args[3], int.Parse(args[4], System.Globalization.CultureInfo.InvariantCulture));
    return 0;
}

// 게임 모드 프로젝트 파일 시험만 돈다(10.4절): --game-project-files <설치 SDK> <빌드할 수 있는 게임 디렉터리>. 현재 디렉터리가 저장소 루트여야 한다.
if (args.Length == 3 && args[0] == "--game-project-files")
{
    var gameToolchain = await NativeToolchains.DiscoverAsync();
    // 사용자 등록부를 읽지 않게 빈 시험 등록부를 준다(본 흐름과 같다).
    string isolated = Directory.CreateTempSubdirectory("rocks-game-project-files-registry-").FullName;
    try
    {
        var gameEnvironment = new Dictionary<string, string?>(gameToolchain.Environment, StringComparer.OrdinalIgnoreCase)
        {
            [SdkRegistries.OverrideVariable] = Path.Combine(isolated, "Sdks.json")
        };
        await GameProjectFilesTests.RunAsync(Path.GetFullPath("out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll"), Path.GetFullPath(args[1]),
            Path.GetFullPath(args[2]), gameToolchain.CompilerPath, gameEnvironment);
    }
    finally
    {
        Directory.Delete(isolated, recursive: true);
    }

    return 0;
}

// 설치 SDK의 엔진 플러그인 시험만 돈다(Docs/Design/BuildTargets 3.14절 BS14c). --game-project에도 들어 있다.
if (args.Length == 1 && args[0] == "--game-engine-plugins")
{
    DirectoryInfo folder = Directory.CreateTempSubdirectory("rocks-game-engine-plugins-");
    try
    {
        await GameEnginePluginTests.RunAsync(folder.FullName);
        return 0;
    }
    finally
    {
        folder.Delete(recursive: true);
    }
}

// 게임 프로젝트 선행 작업(SDK 연결·등록부, snapshot·규칙 탐색 제외, 게임 clean) 시험만 돈다(16절 V8·V9).
if (args.Length == 1 && args[0] == "--game-project")
{
    await GameProjectTests.RunAsync();
    return 0;
}

// unity-profile 명령의 입력 거부만 돈다(현재 디렉터리가 저장소 루트여야 한다).
if (args.Length == 1 && args[0] == "--unity-profile-command")
{
    var temporary = Path.Combine(Path.GetTempPath(), "Rocks unity profile " + Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(temporary);
    try
    {
        await UnityProfileCommandTests.RunAsync(Path.GetFullPath("."), temporary);
        Console.WriteLine("[PASS] unity-profile-command-rejections");
        return 0;
    }
    finally
    {
        Directory.Delete(temporary, recursive: true);
    }
}

// 공개 헤더 검사 시험만 돌린다(작은 fixture 하나라 몇 초다).
if (args.Length == 1 && args[0] == "--public-header-checks")
{
    var temporary = Path.Combine(Path.GetTempPath(), "Rocks header checks " + Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(temporary);
    try
    {
        await PublicHeaderCheckTests.RunAsync(await NativeToolchains.DiscoverAsync(), temporary);
        return 0;
    }
    finally
    {
        Directory.Delete(temporary, recursive: true);
    }
}

// 전체 실행: --root <저장소> [--compiler <clang-cl>] [--jobs <개수>]. --jobs는 이 시험이 부르는 엔진·SDK·게임 빌드의 동시 작업 수다(없으면
// 빌드 도구의 기본값). 엔진 전체 빌드가 여러 번 들어 있어 다른 작업과 함께 도는 컴퓨터에서 줄여 쓴다. --installed-sdk Game|Server를 더하면
// 전체 실행 대신 엔진 런타임을 모두 담은 SDK의 시험만 돈다(InstalledSdkTests). 그 시험은 --header-checks off도 받는다.
// --from sdk를 더하면 앞의 묶음들을 건너뛰고 SDK 내보내기부터 끝까지 돈다(SDK·게임 흐름을 고친 뒤의 확인용 — 전체 실행을 대신하지 않는다).
const string FromOption = "--from";
const string FromSdk = "sdk";
var options = new Dictionary<string, string>(StringComparer.Ordinal);

for (var index = 0; index < args.Length; index += 2)
{
    if (index + 1 >= args.Length || args[index] is not ("--root" or "--compiler" or "--jobs" or FromOption or InstalledSdkTests.Option or InstalledSdkTests.HeaderChecksOption) || !options.TryAdd(args[index], args[index + 1]))
    {
        throw new ArgumentException("Expected unique --root/--compiler/--jobs/--from/--installed-sdk/--header-checks options with values.");
    }
}

if (options.TryGetValue(FromOption, out string? from) && (from != FromSdk || options.ContainsKey(InstalledSdkTests.Option)))
{
    throw new ArgumentException($"{FromOption} supports the value {FromSdk} only, without {InstalledSdkTests.Option}.");
}

var jobs = options.GetValueOrDefault("--jobs");

if (jobs is not null && !(int.TryParse(jobs, System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out int jobCount) &&
    jobCount is > 0 and <= ProcessRunner.MaximumConcurrentProcesses))
{
    throw new ArgumentException($"--jobs must be between 1 and {ProcessRunner.MaximumConcurrentProcesses}.");
}

string[] cliJobs = jobs is null ? [] : ["--jobs", jobs];
string[] msbuildJobs = jobs is null ? [] : ["-p:Jobs=" + jobs];
var root = Path.GetFullPath(options.GetValueOrDefault("--root", "."));
var toolchain = await NativeToolchains.DiscoverAsync(options.GetValueOrDefault("--compiler"));

if (options.TryGetValue(InstalledSdkTests.Option, out string? installedVariant))
{
    return await InstalledSdkTests.RunAsync(root, installedVariant, toolchain, cliJobs, options.GetValueOrDefault(InstalledSdkTests.HeaderChecksOption, "on"));
}

if (options.ContainsKey(InstalledSdkTests.HeaderChecksOption))
{
    throw new ArgumentException($"{InstalledSdkTests.HeaderChecksOption} is supported with {InstalledSdkTests.Option} only.");
}

// 저장소 엔진 버전(단일 출처)이다. SDK manifest·게임 생성 TU·게임 실행 파일이 이 값을 가져야 한다.
var engineVersion = EngineVersion.Read(EngineVersion.PathIn(root));
var cli = Path.Combine(root, "out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll");
var fixture = Path.Combine(Path.GetTempPath(), "Rocks SDK 게임 " + Guid.NewGuid().ToString("N"));
var sdk = Path.Combine(fixture, "installed");
// 게임 fixture는 템플릿에서 new-project로 만든다(이름 SampleGame — 게임 모듈·Game 타깃·기술자 이름이 같고 실행 모듈은 SampleGameLaunch,
// 실행 파일은 SampleGame이다, Docs/Design/ProjectFiles.ko.md 11절, Docs/Design/RocksStrata 30장 STD127).
var game = Path.Combine(fixture, "SampleGame");
// 게임 기본 출력은 <project>/out/<platform>-<target>-<configuration>이다(템플릿 타깃 이름은 Game).
var output = GameProjectLayout.DefaultOutput(game, "SampleGame", NativeConfiguration.Debug);
var reports = Path.Combine(root, "out/sdk-integration");
// CLI 하위 프로세스의 SDK 등록부다(사용자 등록부를 건드리지 않는다). 내보내기는 기본으로 등록하지 않으므로 명시 등록 전까지 파일이 없어야 한다.
var registryFile = Path.Combine(fixture, "registry", "Sdks.json");
var cliEnvironment = new Dictionary<string, string?>(toolchain.Environment, OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal)
{
    [SdkRegistries.OverrideVariable] = registryFile
};

// 도구 환경은 허용 목록의 변수만 담아 ISPC 위치가 빠진다. 기본 위치에 설치하지 않은 PC에서도 Editor 변형(RocksStrata)을 짓게 그대로 넘긴다.
if (Environment.GetEnvironmentVariable(IspcTools.EnvironmentVariable) is { Length: > 0 } ispc)
{
    cliEnvironment[IspcTools.EnvironmentVariable] = ispc;
}

Directory.CreateDirectory(reports);
var cases = new List<object>();
bool success = false;

try
{
    var timer = Stopwatch.StartNew();
    if (from is null)
    {
        await OutputInvocationLockTests.RunAsync();
        MetadataOutputTransactionTests.Run();
        MetadataLayoutTests.Run();
        PackageMicrophoneTests.Run();
        await PackageTextTests.RunAsync(root);
        await AndroidJavaPackageTests.RunAsync(root);
        SdkInventoryTests.Run();
        PublishNoticesTests.Run();
        await SparksCompileRunnerTests.RunAsync(null);
        TargetDefinitionsTests.Run();
        TestProgramsTests.Run();
        TargetKindRulesTests.Run();
        await ProjectFilesWriterTests.RunAsync(root, toolchain);
        IdeErrorLineTests.Run();
        await IdeScriptsTests.RunAsync(root);
        await GameProjectTests.RunAsync();
        MetadataTemporaryCleanupTests.Run();
        MetadataFrontEndTests.Run();
        await PlatformPrivateHeaderTests.RunAsync(toolchain, Path.Combine(fixture, "platform-header"));
        await ShaderParameterRunnerTests.RunAsync(toolchain, Directory.CreateDirectory(Path.Combine(fixture, "shader-parameter-command")).FullName);
        await PublicHeaderCheckTests.RunAsync(toolchain, Path.Combine(fixture, "public-header-checks"));
        await UnityProfileCommandTests.RunAsync(root, Directory.CreateDirectory(Path.Combine(fixture, "unity-profile-command")).FullName,
            options.GetValueOrDefault("--compiler"));
        Pass("output-invocation-lock-and-platform-header-incremental", timer.Elapsed);
        timer.Restart();
    }
    else
    {
        Console.WriteLine("SKIP the suites before the SDK export (--from sdk)");
        cases.Add(new { name = "suites-before-sdk-export", status = "SKIP", durationMs = 0.0 });
    }

    // Server 변형(Docs/Design/BuildTargets 3.7절 BS7b)은 Server 타깃을 빌드하는 호스트에서만 싣는다.
    bool serverVariant = RuleLoader.SupportsPlatform(TargetType.Server, toolchain.Platform);
    // SDK 동작 시험은 작은 엔진 타깃으로 한다(SdkProbe — Docs/Design/BuildTargets 3.14절). 엔진 런타임을 모두 담은 SDK는 --installed-sdk 시험이 본다.
    var exported = await Cli(["sdk", "--root", root, "--target", "SdkProbe", "--configurations", "Debug", "--variants", serverVariant ? "Game+Server" : "Game",
        "--destination", sdk, .. serverVariant ? new[] { "--server-target", "SdkProbeServer" } : []]);
    Require(exported.ExitCode == 0, "SDK export failed: " + exported.StdErr);
    Require(File.Exists(Path.Combine(sdk, "rocks-sdk.json")), "SDK manifest missing");
    // Engine SDK는 Core 값 타입 결합 모듈(CoreTypeBindings — Metadata 모듈)을 descriptor·identity 명세·생성 헤더와 함께 담는다.
    using (var engineManifest = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(sdk, "rocks-sdk.json"))))
    {
        var bindingsEntry = engineManifest.RootElement.GetProperty("Configurations").GetProperty("Debug").GetProperty("Modules").EnumerateArray()
            .Single(module => module.GetProperty("Name").GetString() == "CoreTypeBindings");
        Require(bindingsEntry.GetProperty("Descriptor").GetString() == "Configurations/Debug/Metadata/CoreTypeBindings/CoreTypeBindings.rocksmeta.json" &&
            bindingsEntry.GetProperty("IdentityManifest").GetString() == "Configurations/Debug/Metadata/CoreTypeBindings/CoreTypeBindings.rocksids.json",
            "Engine SDK manifest does not name the CoreTypeBindings descriptor and identity manifest");
        // manifest 버전 10: 5는 Build/Build.version 값을 EngineVersion {Major, Minor, Patch}로 담고(그 파일 자체는 SDK에 없다), 6은 모듈 표
        // 표지를 담고(Core가 ProvidesModuleTable, 서드파티 모듈이 ThirdParty — Docs/Design/ModuleLoader 3.9절), 8은 리플렉션 전용
        // 라이브러리 표지를 없앴다(메타데이터 모듈도 진입점 모듈이다 — 3.10절). 9는 타입별 본문이 생성 헤더가 아니라 SDK 라이브러리에 있고
        // (Docs/Design/ReflectionGeneratedSources.ko.md 5절) 공유 PCH 제공 모듈의 SharedPchHeader를 싣는다(Docs/Design/UnityBuildPch.ko.md 8.4절).
        // 10은 모듈마다 실행 중 적재 모듈 목록 DynamicModules를 싣는다(Docs/Design/ModuleLoader 3.8절 — 엔진 모듈은 아직 쓰지 않아 비어 있다).
        // 11은 모듈마다 로딩 단계 LoadingPhase(이름)와 부트 표지 ProvidesLaunch를 싣는다(3.11절 — 부트 모듈 Core·ModuleLoader·Launch는
        // EarliestPossible, 다른 Core 층 모듈은 PostConfigInit — 층별 기본 단계).
        var sdkModules = engineManifest.RootElement.GetProperty("Configurations").GetProperty("Debug").GetProperty("Modules").EnumerateArray().ToArray();
        // 손으로 쓴 소스가 없던 리플렉션 모듈(CoreTypeBindings)이 모듈 생성 소스(등록 함수 정의)와 진입점 TU를 담은 라이브러리를 갖는다.
        // 표지 칸은 없다.
        string bindingsLibrary = bindingsEntry.GetProperty("Libraries").EnumerateArray().Select(item => item.GetString()!).Single();
        Require(bindingsLibrary.StartsWith("Configurations/Debug/Libraries/CoreTypeBindings.", StringComparison.Ordinal) && File.Exists(Path.Combine(sdk, bindingsLibrary)) &&
            !bindingsEntry.TryGetProperty("ReflectionOnlyLibrary", out _),
            "Engine SDK does not ship the CoreTypeBindings library as an ordinary module library: " + bindingsEntry.GetRawText());
        Require(sdkModules.Single(module => module.GetProperty("Name").GetString() == "Core").GetProperty("ProvidesModuleTable").GetBoolean() &&
            sdkModules.Single(module => module.GetProperty("Name").GetString() == "Zstd").GetProperty("ThirdParty").GetBoolean() &&
            !sdkModules.Single(module => module.GetProperty("Name").GetString() == "Core").GetProperty("ThirdParty").GetBoolean(),
            "Engine SDK manifest does not carry the module table markers");
        Require(sdkModules.All(module => module.GetProperty("DynamicModules").ValueKind == JsonValueKind.Array),
            "Engine SDK manifest does not carry the DynamicModules list of every module");
        string SdkPhase(string name) => sdkModules.Single(module => module.GetProperty("Name").GetString() == name).GetProperty("LoadingPhase").GetString()!;
        Require(SdkPhase("Core") == "EarliestPossible" && SdkPhase("ModuleLoader") == "EarliestPossible" && SdkPhase("Launch") == "EarliestPossible" &&
            SdkPhase("CoreTypeBindings") == "PostConfigInit" &&
            sdkModules.Single(module => module.GetProperty("Name").GetString() == "Launch").GetProperty("ProvidesLaunch").GetBoolean() &&
            !sdkModules.Single(module => module.GetProperty("Name").GetString() == "Core").GetProperty("ProvidesLaunch").GetBoolean(),
            "Engine SDK manifest does not carry the loading phases and the boot marker");
        var sdkEngine = engineManifest.RootElement.GetProperty("EngineVersion");
        Require(engineManifest.RootElement.GetProperty("Version").GetInt32() == InstalledSdk.ManifestVersion &&
            sdkEngine.GetProperty("Major").GetInt32() == engineVersion.Major && sdkEngine.GetProperty("Minor").GetInt32() == engineVersion.Minor &&
            sdkEngine.GetProperty("Patch").GetInt32() == engineVersion.Patch && sdkEngine.EnumerateObject().Count() == 3,
            "Engine SDK manifest does not carry the current version and the Build/Build.version engine version: " + sdkEngine.GetRawText());
        // 모듈 type(Docs/Design/BuildTargets 3.3절 BS2b)을 싣는다. 게임 빌드가 SDK 모듈도 타깃·구성의 type 검사를 받는다.
        Require(sdkModules.All(module => module.GetProperty("Type").GetString() is "Runtime" or "Developer" or "Editor" or "ServerOnly" or "ClientOnly" or "UncookedOnly") &&
            sdkModules.Single(module => module.GetProperty("Name").GetString() == "Core").GetProperty("Type").GetString() == "Runtime",
            "Engine SDK manifest does not carry module types");
    }

    Require(!Directory.GetFiles(sdk, "Build.version", SearchOption.AllDirectories).Any(), "Installed SDK copied Build/Build.version");
    // 설치 SDK는 Build/Toolchain.json을 싣지 않고, SDK 도구가 표를 포함 리소스로 갖는다(Docs/Design/ClangVersionSupport.ko.md 6.1절).
    string sdkToolingCommon = Path.Combine(sdk, "Tools", "Rocks.Build.Cli", "Rocks.Tooling.Common.dll");
    Require(File.Exists(sdkToolingCommon) && ManifestResources(sdkToolingCommon).Contains("Rocks.Toolchain.json"),
        "Installed SDK tools do not carry the Rocks.Toolchain.json resource: " + sdkToolingCommon);

    Require(File.Exists(Path.Combine(sdk, "Configurations/Debug/Metadata/CoreTypeBindings/CoreTypeBindings.rocksmeta.json")) &&
        File.Exists(Path.Combine(sdk, "Configurations/Debug/Metadata/CoreTypeBindings/CoreTypeBindings.rocksids.json")),
        "Engine SDK is missing the CoreTypeBindings descriptor or identity manifest");
    Require(Directory.Exists(Path.Combine(sdk, "Headers/CoreTypeBindings")) &&
        Directory.GetFiles(Path.Combine(sdk, "Headers/CoreTypeBindings"), "CoreValueTypes.generated.h", SearchOption.AllDirectories).Length == 1,
        "Engine SDK is missing the CoreTypeBindings generated header");
    // 모듈 생성 헤더는 등록 함수의 선언만 담아 SDK에 실린다. 정의(모듈 생성 소스)는 SDK 라이브러리에 object로만 들어 있다 — 생성 소스
    // 디렉터리(Generated/<M>/Source)는 include 루트가 아니라 복사되지 않는다(아래 *.cpp 검사).
    string bindingsModuleHeader = Directory.GetFiles(Path.Combine(sdk, "Headers/CoreTypeBindings"), "CoreTypeBindings.module.generated.h", SearchOption.AllDirectories).Single();
    string bindingsModuleHeaderText = File.ReadAllText(bindingsModuleHeader);
    Require(bindingsModuleHeaderText.Contains("RegisterModuleTypes(", StringComparison.Ordinal) &&
        !bindingsModuleHeaderText.Contains("GeneratedType<", StringComparison.Ordinal) && !bindingsModuleHeaderText.Contains("inline", StringComparison.Ordinal),
        "Engine SDK module generated header is not declaration-only:\n" + bindingsModuleHeaderText);
    // 프로젝트 템플릿(Templates/)의 게임 소스는 new-project가 복사하는 원본이라 뺀다(Docs/Design/ProjectFiles.ko.md 11.6절).
    string sdkTemplates = Path.Combine(sdk, "Templates");
    Require(!Directory.GetFiles(sdk, "*.cpp", SearchOption.AllDirectories).Concat(Directory.GetFiles(sdk, "*.c", SearchOption.AllDirectories))
        .Any(file => !DirectoryPath.IsAtOrUnder(file, sdkTemplates)), "Installed SDK contains engine or third-party sources");
    Require(File.Exists(Path.Combine(sdkTemplates, "Game", "Foundation", "Template.json")), "Installed SDK does not carry the project templates");
    Pass("engine-export", timer.Elapsed);

    // MSBuild 경유 빌드를 연속 두 번 하면 두 번째는 0 액션이다. dotnet msbuild는 실행마다 다른 세션 변수
    // (DOTNET_CLI_TELEMETRY_SESSIONID)를 넘기고, 여기서도 실행마다 다른 변수를 더한다 — 허용 목록 밖 변수는 증분 key가 아니다.
    timer.Restart();
    var engineReport = Path.Combine(root, "out", $"dotnet-{(OperatingSystem.IsWindows() ? "windows" : "macos")}-sdkprobe-debug", "action-report.json");
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        var inherited = Environment.GetEnvironmentVariables().Cast<System.Collections.DictionaryEntry>()
            .ToDictionary(entry => (string)entry.Key, entry => (string?)entry.Value,
                OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        inherited["ROCKS_INTEGRATION_SESSION"] = Guid.NewGuid().ToString("N");
        var msbuild = await ProcessRunner.RunAsync(new("dotnet", ["msbuild", Path.Combine(root, "Rocks.proj"), "-t:Build", "-p:RocksTarget=SdkProbe",
            "-p:Configuration=Debug", "-p:Compiler=" + toolchain.CompilerPath, "-nologo", .. msbuildJobs], root, inherited, Timeout: TimeSpan.FromMinutes(20)));
        File.AppendAllText(Path.Combine(reports, "sdk-integration.log"), "msbuild Engine run " + attempt + "\n" + msbuild.StdOut + msbuild.StdErr + "\n");
        Require(msbuild.ExitCode == 0, "MSBuild Engine build failed: " + msbuild.StdOut + msbuild.StdErr);
    }

    var engineSecond = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(engineReport))!;
    Require(engineSecond.Succeeded && engineSecond.ExecutedActions == 0,
        $"The second consecutive MSBuild Engine build executed {engineSecond.ExecutedActions} actions");
    Pass("msbuild-consecutive-build-no-op", timer.Elapsed);

    await NewGame(game);
    // V12(Docs/Design/ProjectFiles.ko.md 16절): 경로·내용에 템플릿 이름 세 철자가 없고, 정의 파일과 README는 복사되지 않으며, ID는 템플릿과 다르다.
    // 비어 있지 않은 대상에는 아무것도 쓰지 않는다.
    timer.Restart();
    foreach (string file in Directory.GetFiles(game, "*", SearchOption.AllDirectories))
    {
        string relative = Path.GetRelativePath(game, file);
        string text = relative + "\n" + File.ReadAllText(file);
        Require(!new[] { "FoundationTemplate", "FOUNDATIONTEMPLATE", "foundationtemplate" }.Any(spelling => text.Contains(spelling, StringComparison.Ordinal)),
            "new-project left the template name in " + relative);
    }

    Require(!File.Exists(Path.Combine(game, "Template.json")) && !File.Exists(Path.Combine(game, "README.ko.md")) &&
        File.Exists(Path.Combine(game, "SampleGame.Target.cs")) && File.Exists(Path.Combine(game, "SampleGameEditor.Target.cs")) &&
        File.Exists(Path.Combine(game, "SampleGameServer.Target.cs")) &&
        File.Exists(Path.Combine(game, "Source", "SampleGameServerLaunch", "SampleGameServerLaunchModule.cpp")) &&
        File.Exists(Path.Combine(game, "Source", "SampleGame", "SampleGameModule.cpp")) &&
        File.Exists(Path.Combine(game, "Source", "SampleGameLaunch", "SampleGameLaunchModule.cpp")),
        "new-project copied the wrong files");
    string[] IdsOf(string manifest) => [.. JsonDocument.Parse(File.ReadAllText(manifest)).RootElement.GetProperty("entries").EnumerateArray()
        .Select(entry => entry.GetProperty("id").GetString()!)];
    string[] templateIds = IdsOf(Path.Combine(root, "Templates", "Game", "Foundation", "Source", "FoundationTemplate", "FoundationTemplate.rocksids.json"));
    string[] gameIds = IdsOf(Path.Combine(game, "Source/SampleGame/SampleGame.rocksids.json"));
    Require(gameIds.Length == templateIds.Length && gameIds.Distinct().Count() == gameIds.Length && !gameIds.Intersect(templateIds).Any(),
        "new-project must reissue every identity: " + string.Join(", ", gameIds));
    var occupied = await Cli("new-project", "--template", Path.Combine(root, "Templates", "Game", "Foundation"), "--name", "SampleGame",
        "--destination", fixture, "--sdk", sdk, "--projectfiles", "off");
    Require(occupied.ExitCode != 0 && occupied.StdErr.Contains("already exists and is not empty", StringComparison.Ordinal) &&
        IdsOf(Path.Combine(game, "Source/SampleGame/SampleGame.rocksids.json")).SequenceEqual(gameIds), "new-project wrote into a non-empty destination: " + occupied.StdErr);
    // SDK CLI로 --sdk 없이(자기 SDK), 템플릿을 이름(Foundation)으로 SDK에서 찾는다.
    string ownParent = Path.Combine(fixture, "own-sdk");
    Directory.CreateDirectory(ownParent);
    var own = await ProcessRunner.RunAsync(new("dotnet", [Path.Combine(sdk, "Tools", "Rocks.Build.Cli", "Rocks.Build.Cli.dll"), "new-project", "--template",
        "Foundation", "--name", "OwnGame", "--destination", ownParent, "--projectfiles", "off"], root, cliEnvironment, Timeout: TimeSpan.FromMinutes(10)));
    Require(own.ExitCode == 0 && File.Exists(Path.Combine(ownParent, "OwnGame", "OwnGame.rocksproject")) &&
        !IdsOf(Path.Combine(ownParent, "OwnGame", "Source", "OwnGame", "OwnGame.rocksids.json")).Intersect(gameIds).Any(),
        "new-project from the SDK CLI without --sdk: " + own.StdOut + own.StdErr);
    // 실패 정리: 재발급이 실패하면(깨진 명세) 새로 만든 디렉터리는 지우고, 있던 빈 디렉터리는 비운 채 남긴다.
    string brokenTemplate = Path.Combine(fixture, "broken-template");
    CopyTree(Path.Combine(root, "Templates", "Game", "Foundation"), brokenTemplate);
    File.WriteAllText(Path.Combine(brokenTemplate, "Source", "FoundationTemplate", "FoundationTemplate.rocksids.json"), "{ \"schema\": 1, \"entries\": [ { \"kind\": \"type\" } ] }");
    foreach (bool existed in new[] { false, true })
    {
        string target = Path.Combine(ownParent, existed ? "KeptGame" : "FreshGame");
        if (existed)
        {
            Directory.CreateDirectory(target);
        }

        var broken = await Cli("new-project", "--template", brokenTemplate, "--name", Path.GetFileName(target), "--destination", ownParent, "--sdk", sdk,
            "--projectfiles", "off");
        Require(broken.ExitCode != 0 && (existed ? Directory.Exists(target) && !Directory.EnumerateFileSystemEntries(target).Any() : !Directory.Exists(target)),
            $"a failed new-project (existed: {existed}) left " + (Directory.Exists(target) ? string.Join(", ", Directory.EnumerateFileSystemEntries(target)) : "nothing") +
            ": " + broken.StdErr);
    }

    // SDK 안에는 만들지 않는다.
    var inside = await Cli("new-project", "--template", Path.Combine(root, "Templates", "Game", "Foundation"), "--name", "InsideGame",
        "--destination", sdk, "--sdk", sdk, "--projectfiles", "off");
    Require(inside.ExitCode != 0 && inside.StdErr.Contains("is inside the installed SDK", StringComparison.Ordinal) &&
        !Directory.Exists(Path.Combine(sdk, "InsideGame")), "new-project wrote into the SDK: " + inside.StdErr);
    Pass("new-project-from-template", timer.Elapsed);
    var originalFiles = Directory.GetFiles(sdk, "*", SearchOption.AllDirectories)
        .ToDictionary(path => path, Hashing.Sha256File, StringComparer.Ordinal);
    foreach (var file in originalFiles.Keys)
    {
        SetReadOnly(file, true);
    }

    timer.Restart();
    // Visual Studio는 .vs 안 IntelliSense DB를 쓰기 권한·공유 없음으로 열어 둔다. 게임 입력 snapshot은 .vs를 읽지 않으므로 빌드가 성공한다(V9).
    var visualStudioDatabase = Path.Combine(game, ".vs", "Game", "v18", "Browse.VC.db");
    Directory.CreateDirectory(Path.GetDirectoryName(visualStudioDatabase)!);
    ProcessResult built;
    using (var locked = new FileStream(visualStudioDatabase, FileMode.Create, FileAccess.ReadWrite, FileShare.None))
    {
        built = await Game();
    }

    Require(built.ExitCode == 0, "External game build failed: " + built.StdOut + built.StdErr);
    var initial = ReadActionReport();
    // 게임 빌드는 게임 모듈의 소스만 컴파일한다. SDK가 나른 공유 PCH 헤더(SharedPchHeader — 게임이 닿는 제공 모듈 ObjectRuntime)는 게임
    // 인자로 게임 출력에 미리 컴파일한다(Docs/Design/UnityBuildPch.ko.md 8.4절). 그 Pch action의 모듈 이름은 제공 모듈이지만 엔진
    // 소스를 컴파일하는 것이 아니다.
    Require(initial.Succeeded && initial.ExecutedActions > 0 &&
        initial.Actions.All(action => action.Module is "SampleGame" or "SampleGameLaunch" || action.Kind == "Pch"),
        "Game build compiled an engine module or failed");
    // 실행 모듈 SampleGameLaunch의 실행 파일 이름은 ExecutableName(프로젝트 이름)이다.
    Require(Path.GetFileNameWithoutExtension(initial.ModuleOutputs["SampleGameLaunch"]) == "SampleGame",
        "The game executable must keep the project name: " + initial.ModuleOutputs["SampleGameLaunch"]);
    // 링크한 서드파티의 고지 파일이 실행 파일 옆에 있다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절). 제목은 폴더·모듈 이름(Zstd)이 아니라
    // manifest의 이름이다.
    string notices = File.ReadAllText(Path.Combine(Path.GetDirectoryName(initial.ModuleOutputs["SampleGameLaunch"])!, ThirdPartyNotices.FileName));
    Require(notices.Contains("\nZstandard ", StringComparison.Ordinal) && notices.Contains("\nUnicodeData ", StringComparison.Ordinal),
        "The game notices lack a linked library: " + notices[..Math.Min(notices.Length, 400)]);
    Require(initial.Actions.Count(action => action.Kind == "Pch") == 1 && initial.Actions.Single(action => action.Kind == "Pch").Module == "ObjectRuntime" &&
        initial.Actions.Single(action => action.Kind == "Pch").OutputPath.StartsWith(Path.Combine(game, "out"), StringComparison.OrdinalIgnoreCase),
        "Game build must precompile the SDK's shared PCH header once in its own output: " +
        string.Join(", ", initial.Actions.Where(action => action.Kind == "Pch").Select(action => action.Module + " " + action.OutputPath)));
    var run = await ProcessRunner.RunAsync(new(initial.ModuleOutputs["SampleGameLaunch"], [], game, toolchain.Environment));
    Require(run.ExitCode == 0, "External game's generated CLASS/PROPERTY runtime failed");
    // 전용 서버(Docs/Design/BuildTargets 3.7절 BS7b): 같은 게임 모듈을 클라이언트 코드 없이 컴파일하고 Server 변형 라이브러리로 링크해 실행한다.
    if (serverVariant)
    {
        var serverBuilt = await Cli("game", "--sdk", sdk, "--project", game, "--target", "SampleGameServer", "--configuration", "Debug");
        Require(serverBuilt.ExitCode == 0, "Dedicated server build failed: " + serverBuilt.StdOut + serverBuilt.StdErr);
        string serverOutput = GameProjectLayout.DefaultOutput(game, "SampleGameServer", NativeConfiguration.Debug);
        var serverReport = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(serverOutput, "action-report.json")))!;
        string serverExecutable = serverReport.ModuleOutputs["SampleGameServerLaunch"];
        Require(Path.GetFileNameWithoutExtension(serverExecutable) == "SampleGameServer", "The server executable must be named like the target: " + serverExecutable);
        Require(serverReport.Actions.All(action => action.Module is "SampleGame" or "SampleGameServerLaunch" || action.Kind == "Pch"),
            "The server build compiled an engine module or the Game executable module");
        Require(File.ReadAllText(Path.Combine(serverOutput, "BuildInfo/SampleGameServerLaunch.BuildInfo.cpp")).Contains("return TargetType::Server;", StringComparison.Ordinal),
            "The server BuildInfo does not carry the Server target type");
        Require(File.ReadAllText(Path.Combine(Path.GetDirectoryName(serverExecutable)!, ThirdPartyNotices.FileName)).Contains("\nZstandard ", StringComparison.Ordinal),
            "The server notices lack a linked library");
        var serverRun = await ProcessRunner.RunAsync(new(serverExecutable, [], game, toolchain.Environment));
        Require(serverRun.ExitCode == 0, $"The dedicated server failed at runtime with {serverRun.ExitCode}");
        string serverLibraries = Path.Combine(sdk, "Configurations", "Debug", "Server", "Libraries");
        Require(Directory.GetFiles(serverLibraries).Length != 0 && Directory.GetFiles(serverLibraries).All(file => !File.Exists(Path.Combine(sdk, "Libraries",
            Path.GetFileName(file)))), "The Server variant libraries must stay under Configurations/Debug/Server");
    }

    // 모듈 표(Docs/Design/ModuleLoader 3.2절): SDK Core(ProvidesModuleTable)에 닿는 게임 실행 파일은 모듈 표 TU를 가진다. 표는 SDK 모듈의
    // 진입점과 게임 모듈 자신(템플릿의 SampleGameModule.cpp)을 참조하고 서드파티 모듈은 싣지 않는다. 링크가 성공했으므로 모든 진입점이 있다.
    // 리플렉션 생성 소스만으로 된 SDK 라이브러리(CoreTypeBindings)는 진입점이 없으므로 표에 들지 않는다.
    var gameTable = File.ReadAllText(Path.Combine(output, "GeneratedSources/SampleGameLaunch/SampleGameLaunch.ModuleTable.cpp"));
    Require(gameTable.Contains("{\"Core\", &RocksModuleEntry_Core, nullptr, 0,", StringComparison.Ordinal) &&
        gameTable.Contains("{\"SampleGame\", &RocksModuleEntry_SampleGame,", StringComparison.Ordinal) &&
        !gameTable.Contains("Zstd", StringComparison.Ordinal) && !gameTable.Contains("CoreTypeBindings", StringComparison.Ordinal) &&
        !gameTable.Contains(sdk, StringComparison.OrdinalIgnoreCase),
        "Game module table does not list the SDK modules and the game module:\n" + gameTable);
    // 게임 소유 메타데이터 모듈(게임 모듈 SampleGame)은 자기 모듈 생성 소스를 내고 그 모듈의 번역 단위로 컴파일한다. SDK 모듈의 생성
    // 소스는 기대하지도 다시 만들지도 않는다(등록 함수의 정의는 SDK 라이브러리에서 링크된다 — 위 실행이 성공했다).
    // 타입별 생성 소스(GameObject.h의 타입 본문)도 같은 모듈의 번역 단위다.
    string gameModuleSource = Path.Combine(output, "Generated/SampleGame/Source/SampleGame.module.generated.cpp");
    string gameTypeSource = Path.Combine(output, "Generated/SampleGame/Source/Public/GameObject.generated.cpp");
    using (var gameDatabase = JsonDocument.Parse(File.ReadAllText(initial.CompilationDatabasePath)))
    {
        foreach (string generatedSource in new[] { gameModuleSource, gameTypeSource })
        {
            Require(File.Exists(generatedSource) && gameDatabase.RootElement.EnumerateArray().Any(record =>
                    string.Equals(Path.GetFullPath(record.GetProperty("file").GetString()!), Path.GetFullPath(generatedSource),
                        OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal)),
                "Game build did not generate and compile the SampleGame generated source " + generatedSource);
        }
    }

    Require(!Directory.Exists(Path.Combine(output, "Generated/CoreTypeBindings")), "Game build generated sources for an imported SDK module");
    Pass("read-only-sdk-external-game-reflection", timer.Elapsed);

    // SDK 연결(Docs/Design/ProjectFiles.ko.md 10.1·10.2절): 내보내기는 기본으로 등록하지 않는다. 명시 등록 뒤 --sdk 없는 게임 빌드는
    // engineVersion으로 같은 SDK를 골라 0 action이다. 등록을 지우면 고를 SDK가 없다는 오류다.
    timer.Restart();
    Require(!File.Exists(registryFile), "SDK export registered the SDK without --register on");
    var registered = await Tool("sdk-register", "--sdk", sdk);
    Require(registered.ExitCode == 0 && File.Exists(registryFile), "sdk-register failed: " + registered.StdOut + registered.StdErr);
    var associated = await Cli("game", "--project", game, "--configuration", "Debug");
    Require(associated.ExitCode == 0 && associated.StdOut.Contains("Installed SDK: ", StringComparison.Ordinal) && ReadActionReport().ExecutedActions == 0,
        "Game build without --sdk did not pick the registered SDK or rebuilt: " + associated.StdOut + associated.StdErr);
    var unregistered = await Tool("sdk-unregister", "--sdk", sdk);
    Require(unregistered.ExitCode == 0, "sdk-unregister failed: " + unregistered.StdOut + unregistered.StdErr);
    var unassociated = await Cli("game", "--project", game, "--configuration", "Debug");
    Require(unassociated.ExitCode != 0 && (unassociated.StdOut + unassociated.StdErr).Contains("no SDK is registered", StringComparison.Ordinal),
        "Game build without --sdk and without a registered SDK must fail: " + unassociated.StdOut + unassociated.StdErr);
    Pass("sdk-registry-game-without-sdk", timer.Elapsed);

    // 빌드 주입 상수(B7): SDK의 Core(ProvidesBuildInfo)에 닿는 게임 실행 파일에 BuildInfo TU가 들어가고, manifest는 SDK 경로를
    // sdk: 키로 쓰며 SDK·프로젝트 절대 경로를 담지 않는다.
    timer.Restart();
    var gameBuildInfo = Path.Combine(output, "BuildInfo/SampleGameLaunch.BuildInfo.txt");
    Require(File.Exists(gameBuildInfo) && File.Exists(Path.Combine(output, "BuildInfo/SampleGameLaunch.BuildInfo.cpp")),
        "Game build did not generate the SampleGame BuildInfo files");
    // SDK 게임 빌드도 타깃 규칙의 종류를 요청에 싣는다: 빌드 정보 TU가 Game을 돌려준다(Docs/Design/BuildTargets 3.2절 BS2a).
    Require(File.ReadAllText(Path.Combine(output, "BuildInfo/SampleGameLaunch.BuildInfo.cpp")).Contains("return TargetType::Game;", StringComparison.Ordinal),
        "The SDK game build information must report the Game target type");
    var gameManifest = File.ReadAllText(gameBuildInfo);
    Require(gameManifest.Contains("\ninput: sdk:Headers/", StringComparison.Ordinal) && gameManifest.Contains("\narg: sdk:Configurations/Debug/Libraries/", StringComparison.Ordinal) &&
        gameManifest.Contains("\nhost-dependent: no\n", StringComparison.Ordinal), "Game BuildInfo manifest lacks sdk: keys:\n" + gameManifest);
    foreach (var absolute in new[] { sdk, game, fixture })
    {
        Require(!gameManifest.Contains(absolute, StringComparison.OrdinalIgnoreCase) &&
            !gameManifest.Contains(absolute.Replace('\\', '/'), StringComparison.OrdinalIgnoreCase),
            "Game BuildInfo manifest contains an absolute host path: " + absolute);
    }

    Require(initial.ToolchainFingerprint is not null && initial.ToolBuildIds.TryGetValue("SampleGameLaunch", out var sampleId) &&
        sampleId == Hashing.Sha256File(gameBuildInfo), "Game action report does not carry the fingerprint and sha256(SampleGame.BuildInfo.txt)");
    // 게임은 SDK manifest의 엔진 버전을 주입한다(저장소 파일을 읽지 않는다 — 여기서는 같은 저장소에서 내보낸 SDK라 값이 같다).
    var gameSource = File.ReadAllText(Path.Combine(output, "BuildInfo/SampleGameLaunch.BuildInfo.cpp"));
    Require(gameManifest.StartsWith($"rocks-tool-build-id 3\nexecutable: SampleGameLaunch\nengine-version: {engineVersion}\n", StringComparison.Ordinal) &&
        gameSource.Contains($"    return {{{engineVersion.Major}, {engineVersion.Minor}, {engineVersion.Patch}}};\n", StringComparison.Ordinal),
        "Game BuildInfo does not carry the SDK engine version:\n" + gameSource);
    Pass("game-buildinfo-sdk-keys", timer.Elapsed);

    // 잘못된 새 ID 발급은 이름 변경을 대체하지 못한다. 실패 시 기존 생성물을 보존한다.
    timer.Restart();
    string gameHeader = Path.Combine(game, "Source/SampleGame/GameObject.h");
    string gameMain = Path.Combine(game, "Source/SampleGameLaunch/Main.cpp");
    string gameIdentity = Path.Combine(game, "Source/SampleGame/SampleGame.rocksids.json");
    string generatedIdentityHeader = Path.Combine(output, "Generated/SampleGame/Public/GameObject.generated.h");
    string identityOriginalHeader = File.ReadAllText(gameHeader);
    string originalMain = File.ReadAllText(gameMain);
    byte[] originalIdentity = File.ReadAllBytes(gameIdentity);
    string generatedBefore = Hashing.Sha256File(generatedIdentityHeader);
    string metadataTool = Path.Combine(root, "out/dotnet/bin/Rocks.MetaCompiler/Debug/net10.0/Rocks.MetaCompiler.dll");
    async Task<ProcessResult> Ids(params string[] arguments) => await ProcessRunner.RunAsync(new("dotnet",
        new[] { metadataTool, "ids" }.Concat(arguments).ToArray(), root, toolchain.Environment));
    try
    {
        File.WriteAllText(gameHeader, identityOriginalHeader.Replace("health", "armor", StringComparison.Ordinal));
        var added = await Ids("add", "--manifest", gameIdentity, "--field", "samplegame::GameObject::armor");
        Require(added.ExitCode == 0, "Could not prepare accidental replacement fixture: " + added.StdErr);
        var rejected = await Game();
        Require(rejected.ExitCode != 0 && rejected.StdErr.Contains("missing from target sources", StringComparison.Ordinal),
            "An unretired field disappeared after an unrelated ID was issued: " + rejected.StdErr);
        Require(Hashing.Sha256File(generatedIdentityHeader) == generatedBefore,
            "Failed identity validation published generated metadata.");
        File.WriteAllBytes(gameIdentity, originalIdentity);
        File.WriteAllText(gameHeader, identityOriginalHeader);
        Require((await Game()).ExitCode == 0, "Game did not recover after rejected identity change");

        // new-project가 다시 발급한 ID다(템플릿 ID와 다르다). 이름을 바꿔도 이 값이 남아야 한다.
        string healthId = JsonDocument.Parse(File.ReadAllBytes(gameIdentity)).RootElement.GetProperty("entries").EnumerateArray()
            .Single(value => value.GetProperty("name").GetString() == "samplegame::GameObject::health").GetProperty("id").GetString()!;
        var renamed = await Ids("rename", "--manifest", gameIdentity, "--kind", "field", "--old",
            "samplegame::GameObject::health", "--new", "samplegame::GameObject::hitPoints");
        Require(renamed.ExitCode == 0, "Could not rename identity: " + renamed.StdErr);
        File.WriteAllText(gameHeader, identityOriginalHeader.Replace("health", "hitPoints", StringComparison.Ordinal));
        File.WriteAllText(gameMain, originalMain.Replace("health", "hitPoints", StringComparison.Ordinal));
        var renamedBuild = await Game();
        Require(renamedBuild.ExitCode == 0, "Game failed after explicit identity rename: " + renamedBuild.StdErr);
        var renamedResult = ReadActionReport();
        var renamedRun = await ProcessRunner.RunAsync(new(renamedResult.ModuleOutputs["SampleGameLaunch"], [], game, toolchain.Environment));
        Require(renamedRun.ExitCode == 0, "Renamed game failed at runtime");
        using var identityJson = JsonDocument.Parse(File.ReadAllBytes(gameIdentity));
        var entry = identityJson.RootElement.GetProperty("entries").EnumerateArray()
            .Single(value => value.GetProperty("name").GetString() == "samplegame::GameObject::hitPoints");
        Require(entry.GetProperty("id").GetString() == healthId,
            "Explicit field rename changed its stable ID");
    }
    finally
    {
        File.WriteAllText(gameHeader, identityOriginalHeader);
        File.WriteAllText(gameMain, originalMain);
        File.WriteAllBytes(gameIdentity, originalIdentity);
    }

    Require((await Game()).ExitCode == 0, "Game did not recover after identity integration test");
    Pass("identity-rename-and-orphan-rejection", timer.Elapsed);

    // SDK descriptor import: 리플렉션 fixture 모듈을 담은 SDK를 내보내고(엔진 SDK의 출력 디렉터리를 같이 써 다시
    // 컴파일하지 않는다), 게임 모듈이 그 SDK 모듈의 타입을 상속·참조한다. SDK 모듈은 다시 생성하지 않는다.
    timer.Restart();
    var reflectionSdk = Path.Combine(fixture, "installed-reflection");
    var engineOutput = Path.Combine(root, "out", $"dotnet-{(OperatingSystem.IsWindows() ? "windows" : "macos")}-sdkprobe-debug");
    var reflectionExport = await Cli("sdk", "--root", root, "--target", "ReflectionFixtures", "--configurations", "Debug",
        "--destination", reflectionSdk, "--output", engineOutput);
    Require(reflectionExport.ExitCode == 0, "Reflection fixture SDK export failed: " + reflectionExport.StdOut + reflectionExport.StdErr);
    using (var sdkManifest = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(reflectionSdk, "rocks-sdk.json"))))
    {
        var sdkModules = sdkManifest.RootElement.GetProperty("Configurations").GetProperty("Debug").GetProperty("Modules").EnumerateArray().ToArray();
        var fixtureModule = sdkModules.Single(module => module.GetProperty("Name").GetString() == "ReflectionTestFixtures");
        Require(fixtureModule.GetProperty("Descriptor").GetString() == "Configurations/Debug/Metadata/ReflectionTestFixtures/ReflectionTestFixtures.rocksmeta.json" &&
            fixtureModule.GetProperty("IdentityManifest").GetString() == "Configurations/Debug/Metadata/ReflectionTestFixtures/ReflectionTestFixtures.rocksids.json",
            "SDK manifest does not name the fixture module's descriptor and identity manifest");
        // fixture 모듈은 Core 값 타입 결합 모듈(CoreTypeBindings — 역시 Metadata 모듈)에 의존한다.
        var bindingsModule = sdkModules.Single(module => module.GetProperty("Name").GetString() == "CoreTypeBindings");
        Require(bindingsModule.GetProperty("Descriptor").GetString() == "Configurations/Debug/Metadata/CoreTypeBindings/CoreTypeBindings.rocksmeta.json",
            "SDK manifest does not name the CoreTypeBindings descriptor");
        Require(sdkModules.Where(module => module.GetProperty("Name").GetString() is not ("ReflectionTestFixtures" or "CoreTypeBindings"))
            .All(module => module.GetProperty("Descriptor").ValueKind == JsonValueKind.Null && module.GetProperty("IdentityManifest").ValueKind == JsonValueKind.Null),
            "SDK module without reflection headers exported metadata");
        Require(File.Exists(Path.Combine(reflectionSdk, "Headers/ReflectionTestFixtures/1/ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h")),
            "SDK is missing the fixture module's generated public headers");
        // 손으로 쓴 소스가 없던 두 리플렉션 모듈이 SDK 라이브러리를 갖는다(게임이 등록 함수를 선언으로 부르고, 게임 모듈 표가 진입점을
        // 참조해 여기서 링크한다).
        foreach (var reflected in new[] { fixtureModule, bindingsModule })
        {
            string name = reflected.GetProperty("Name").GetString()!;
            string[] libraries = reflected.GetProperty("Libraries").EnumerateArray().Select(item => item.GetString()!).ToArray();
            Require(libraries.Length == 1 && libraries[0].StartsWith("Configurations/Debug/Libraries/" + name + ".", StringComparison.Ordinal) &&
                File.Exists(Path.Combine(reflectionSdk, libraries[0])) && !reflected.TryGetProperty("ReflectionOnlyLibrary", out _),
                $"SDK does not ship the {name} library: " + reflected.GetRawText());
        }

        Require(!Directory.GetFiles(reflectionSdk, "*.generated.cpp", SearchOption.AllDirectories).Any(), "SDK shipped a reflection generated source");
    }

    // 게임에는 메타데이터 모듈이 둘이다: 라이브러리 GameCore(CoreThing : SDK Base)와 게임 모듈 SampleGame
    // (FixtureChild : GameCore의 CoreThing, SDK Node 참조). 실행 모듈 SampleGameLaunch가 둘을 링크해 확인한다. 한 빌드 안에서 stage descriptor import와 stage 생성 루트
    // 치환, 상위 모듈 실패 시 미게시, 지운 리플렉션 헤더의 생성물 삭제를 확인한다.
    var reflectionGame = Path.Combine(fixture, "reflection", "SampleGame");
    var reflectionOutput = GameProjectLayout.DefaultOutput(reflectionGame, "SampleGame", NativeConfiguration.Debug);
    await NewGame(reflectionGame);
    // 같은 템플릿에서 만든 두 프로젝트도 ID가 다르다(V12).
    Require(!JsonDocument.Parse(File.ReadAllText(Path.Combine(reflectionGame, "Source/SampleGame/SampleGame.rocksids.json"))).RootElement.GetProperty("entries").EnumerateArray()
        .Select(entry => entry.GetProperty("id").GetString()).Intersect(JsonDocument.Parse(File.ReadAllText(Path.Combine(game, "Source/SampleGame/SampleGame.rocksids.json")))
        .RootElement.GetProperty("entries").EnumerateArray().Select(entry => entry.GetProperty("id").GetString())).Any(),
        "two projects from the same template share identities");
    var reflectionRules = Path.Combine(reflectionGame, "Source/SampleGame/SampleGame.Build.cs");
    var reflectionRulesText = File.ReadAllText(reflectionRules);
    Require(reflectionRulesText.Contains("PublicDependencies = [\"ObjectRuntime\"]", StringComparison.Ordinal) &&
        !reflectionRulesText.Contains("Metadata", StringComparison.Ordinal), "Game template rules changed; update the SDK descriptor fixture");
    // ObjectSerialization: 게임이 GameCore의 배열 필드를 그래프로 저장·복원한다(SDK 모듈로 링크만 한다). 리플렉션 헤더(FixtureChild.h 포함)는
    // 빌드가 표지로 찾는다(Docs/Design/ReflectionFoundations.ko.md 1.10절). 공개 의존이라 실행 모듈도 그 헤더를 본다.
    File.WriteAllText(reflectionRules, reflectionRulesText
        .Replace("PublicDependencies = [\"ObjectRuntime\"]", "PublicDependencies = [\"ObjectRuntime\", \"GameCore\", \"ObjectSerialization\"]", StringComparison.Ordinal));
    var reflectionProject = Path.Combine(reflectionGame, "SampleGame.rocksproject");
    var reflectionProjectText = File.ReadAllText(reflectionProject);
    const string sampleModuleEntry = "{ \"name\": \"SampleGame\", \"type\": \"Runtime\", \"loadingPhase\": \"Default\" }";
    Require(reflectionProjectText.Contains(sampleModuleEntry, StringComparison.Ordinal), "Game template descriptor changed; update the SDK descriptor fixture");
    // GameCore는 SDK의 시험 fixture 모듈(ReflectionTestFixtures — Developer)에 의존하므로 Developer다(Docs/Design/BuildTargets 3.3절 BD25 — Runtime
    // 모듈은 Developer 모듈에 의존할 수 없다). GameCore에 의존하는 게임 모듈 SampleGame도 그래서 Developer다(실행 모듈은 이 규칙에서 빠진다).
    // 이 게임 빌드는 Debug라 Developer 모듈이 들어간다.
    File.WriteAllText(reflectionProject, reflectionProjectText.Replace(sampleModuleEntry,
        sampleModuleEntry.Replace("Runtime", "Developer", StringComparison.Ordinal) +
        ",\n    { \"name\": \"GameCore\", \"type\": \"Developer\", \"loadingPhase\": \"Default\" }", StringComparison.Ordinal));
    var coreRules = Path.Combine(reflectionGame, "GameCore.Build.cs");
    const string coreRulesText = """
        using Rocks.Build;
        using Rocks.Build.Rules;

        public sealed class GameCoreModule : ModuleRules
        {
            public override NativeModuleInput Configure(BuildContext context) => new()
            {
                Name = "GameCore",
                PublicIncludeDirectories = [context.PathInRoot("Core/Public")],
                PublicDependencies = ["ReflectionTestFixtures", "CoreTypeBindings"],
                ModuleDirectory = "Core"
            };
        }

        """;
    File.WriteAllText(coreRules, coreRulesText);
    Directory.CreateDirectory(Path.Combine(reflectionGame, "Core/Public/GameCore"));
    var coreHeader = Path.Combine(reflectionGame, "Core/Public/GameCore/CoreThing.h");
    // B5c: 배열 필드(Array<int32>·ObjectRefArray·Array<rocks::Vec3>·참조 struct의 StructRefArray)를 SDK descriptor import와 함께
    // 쓰고, 상속한 FixtureChild가 그래프로 저장·복원한다(Docs/Design/ReflectionFoundations.ko.md 5.6절 SDK 시험).
    const string coreHeaderText = """
        #pragma once

        #include <Core/Containers/Array.h>
        #include <Core/Math/Vector3.h>
        #include <Meta/Annotations.h>
        #include <Object/ObjectRefArray.h>
        #include <Object/StructRefArray.h>
        #include <ReflectionTestFixtures/ArrayFixture.h>
        #include <ReflectionTestFixtures/ReflectionFixture.h>

        namespace sample {

        ROCKS_STRUCT()
        struct Socket {
            ROCKS_GENERATED_BODY()

            explicit Socket(rocks::Allocator& allocator) noexcept : name(allocator) {
            }

            ROCKS_PROPERTY() rocks::ObjectRef<rocks::reflection_fixture::Node> target;
            ROCKS_PROPERTY() rocks::String name;
        };

        ROCKS_CLASS()
        struct ROCKS_GAMECORE_API CoreThing : rocks::reflection_fixture::Base {
            ROCKS_GENERATED_BODY()

            explicit CoreThing(rocks::Allocator& allocator) noexcept
                : levels(allocator), links(allocator), path(allocator), sockets(allocator), fixtureSlots(allocator) {
            }

            ROCKS_PROPERTY() rocks::int32 level = 1;
            ROCKS_PROPERTY() rocks::Vec3 offset;
            ROCKS_PROPERTY() rocks::Array<rocks::int32> levels;
            ROCKS_PROPERTY() rocks::ObjectRefArray<rocks::reflection_fixture::Node> links;
            ROCKS_PROPERTY() rocks::Array<rocks::Vec3> path;
            ROCKS_PROPERTY() rocks::StructRefArray<Socket> sockets;
            // 설치 SDK의 참조 struct 원소다(SDK 생성 헤더의 GeneratedType<ArraySlot>::Trace가 이 게임에서 인스턴스화된다).
            ROCKS_PROPERTY() rocks::StructRefArray<rocks::reflection_fixture::ArraySlot> fixtureSlots;
        };

        } // namespace sample

        """;
    File.WriteAllText(coreHeader, coreHeaderText);
    File.WriteAllText(Path.Combine(reflectionGame, "Core/Public/GameCore/Extra.h"), """
        #pragma once

        #include <Meta/Annotations.h>
        #include <Object/Object.h>

        namespace sample {

        ROCKS_CLASS()
        struct Extra final : rocks::Object {
            ROCKS_GENERATED_BODY()
        };

        } // namespace sample

        """);
    var childHeader = Path.Combine(reflectionGame, "Source/SampleGame/FixtureChild.h");
    const string childHeaderText = """
        #pragma once

        #include <GameCore/CoreThing.h>
        #include <Meta/Annotations.h>

        namespace sample {

        ROCKS_CLASS()
        struct FixtureChild final : CoreThing {
            ROCKS_GENERATED_BODY()

            explicit FixtureChild(rocks::Allocator& allocator) noexcept : CoreThing(allocator) {
            }

            ROCKS_PROPERTY() rocks::ObjectRef<rocks::reflection_fixture::Node> link;
        };

        } // namespace sample

        """;
    File.WriteAllText(childHeader, childHeaderText);
    File.WriteAllText(Path.Combine(reflectionGame, "Source/SampleGameLaunch/Main.cpp"), """
        #include <SampleGame/SampleGame.module.generated.h>
        #include <FixtureChild.generated.h>
        #include <GameCore/CoreThing.generated.h>
        #include <CoreTypeBindings/CoreValueTypes.generated.h>
        #include <ReflectionTestFixtures/ArrayFixture.generated.h>
        #include <ReflectionTestFixtures/ReflectionFixture.generated.h>
        #include <Core/Build/BuildInfo.h>
        #include <Core/Memory/SystemAllocator.h>
        #include <Object/ConstructionContext.h>
        #include <Object/PropertyPath.h>
        #include <ObjectSerialization/ObjectGraph.h>

        // 이 실행 파일에 주입한 엔진 버전이 SDK manifest의 EngineVersion과 같다(시험이 기대 값을 소스에 넣는다).
        bool HasSdkEngineVersion() noexcept {
            return rocks::build::CurrentEngineVersion() == rocks::EngineVersion{ROCKS_SDK_ENGINE_VERSION};
        }

        // 경로 편집 종류다.
        enum class PathEdit { Write, Insert, Remove };

        // 문자열 경로 text를 type 스키마로 해석해 편집한다: Write는 value를 쓰고, Insert는 value를 넣으며(nullptr이면 기본 원소),
        // Remove는 원소를 지우고 단일 값 원소면 value(FieldValue*로 받는다)에 지운 값을 담는다. 성공하면 true다.
        bool EditPath(rocks::ObjectRegistry& objects, const rocks::TypeLease& type, rocks::ObjectHandle handle, const char* text,
            rocks::FieldValue* value, PathEdit edit) {
            rocks::PropertyPathBuffer path;
            if (!rocks::ParsePropertyPath(type, rocks::StringView(text), path)) {
                return false;
            }

            switch (edit) {
            case PathEdit::Write:
                return static_cast<bool>(rocks::PathWrite(objects, objects.OwnerAccess(), handle, path.View(), *value));
            case PathEdit::Insert:
                return static_cast<bool>(rocks::PathInsertElement(objects, objects.OwnerAccess(), handle, path.View(), value));
            default:
                return static_cast<bool>(rocks::PathRemoveElement(objects, objects.OwnerAccess(), handle, path.View(), value));
            }
        }

        bool SameBytes(rocks::Span<const rocks::uint8> left, rocks::Span<const rocks::uint8> right) {
            if (left.Size() != right.Size()) {
                return false;
            }

            for (rocks::usize index = 0; index < left.Size(); ++index) {
                if (left[index] != right[index]) {
                    return false;
                }
            }

            return true;
        }

        // B6b: 다른 모듈(GameCore)에서 상속한 필드를 이 게임 모듈의 생성 path thunk로 쓴다 — 상속 배열 원소 교체, StructRefArray
        // 원소의 멤버, SDK Binds 미러(Vec3) 멤버, 설치 SDK struct(ArraySlot) 원소의 멤버, ObjectRefArray 원소, Array<Vec3> 기본 원소
        // 삽입과 그 멤버, 상속 Array<int32> 원소 삭제(removed). 성공하면 true다.
        bool EditInheritedFields(rocks::Allocator& allocator, rocks::TypeRegistry& types, rocks::ObjectRegistry& objects,
            rocks::ObjectHandle handle, rocks::ObjectHandle node) {
            auto type = types.Acquire(rocks::TypeIdOf<sample::FixtureChild>());
            if (!type) {
                return false;
            }

            rocks::FieldValue level(allocator);
            level.kind = rocks::ValueKind::Int32;
            level.signedInteger = -9;
            rocks::FieldValue hand(allocator);
            hand.kind = rocks::ValueKind::Utf8String;
            rocks::FieldValue slot(allocator);
            slot.kind = rocks::ValueKind::Utf8String;
            rocks::FieldValue y(allocator);
            y.kind = rocks::ValueKind::Float32;
            y.float32 = 2.5f;
            rocks::FieldValue x(allocator);
            x.kind = rocks::ValueKind::Float32;
            x.float32 = 7.0f;
            rocks::FieldValue link(allocator);
            link.kind = rocks::ValueKind::ObjectReference;
            link.reference = node;
            if (!hand.string.TryAssign("path hand") || !slot.string.TryAssign("path fixture")) {
                return false;
            }

            rocks::FieldValue removed(allocator);
            const rocks::TypeLease& lease = type.Value();
            return EditPath(objects, lease, handle, "levels[1]", &level, PathEdit::Write) &&
                EditPath(objects, lease, handle, "sockets[0].name", &hand, PathEdit::Write) &&
                EditPath(objects, lease, handle, "offset.y", &y, PathEdit::Write) &&
                EditPath(objects, lease, handle, "fixtureSlots[0].name", &slot, PathEdit::Write) &&
                EditPath(objects, lease, handle, "links[1]", &link, PathEdit::Write) &&
                EditPath(objects, lease, handle, "path[1]", nullptr, PathEdit::Insert) &&
                EditPath(objects, lease, handle, "path[1].x", &x, PathEdit::Write) &&
                EditPath(objects, lease, handle, "levels[0]", &removed, PathEdit::Remove) &&
                removed.kind == rocks::ValueKind::Int32 && removed.signedInteger == 3;
        }

        // GameCore에서 상속한 배열 필드(Array<int32>·ObjectRefArray·Array<rocks::Vec3>·StructRefArray, 설치 SDK의 참조 struct
        // 원소 StructRefArray<ArraySlot>)를 source에서 저장해 target으로 복원한다. 배열 원소(ObjectRefArray 원소·StructRefArray
        // 원소 안 참조)로만 닿는 SDK 객체(Node 둘·ArrayOwner 하나)가 수집에서 살아야 한다. 저장 전에 일부 필드를 경로로 바꾼다
        // (EditInheritedFields). 성공하면 0, 실패하면 단계 번호다(root는 돌아갈 때 놓는다).
        int RoundTripArrays(rocks::Allocator& allocator, rocks::TypeRegistry& types, rocks::ObjectRegistry& source, rocks::ObjectRegistry& target) {
            using rocks::reflection_fixture::ArrayOwner;
            using rocks::reflection_fixture::Node;
            rocks::ConstructionContext transaction(source, source.OwnerAccess());
            auto thing = transaction.Create<sample::FixtureChild>(rocks::TypeIdOf<sample::FixtureChild>());
            auto first = transaction.Create<Node>(rocks::TypeIdOf<Node>());
            auto second = transaction.Create<Node>(rocks::TypeIdOf<Node>());
            auto third = transaction.Create<ArrayOwner>(rocks::TypeIdOf<ArrayOwner>());
            if (!thing || !first || !second || !third) {
                return 8;
            }

            auto value = transaction.Get<sample::FixtureChild>(thing.Value());
            if (!value) {
                return 8;
            }

            sample::FixtureChild& child = *value.Value();
            const rocks::ObjectHandle links[] = {first.Value(), rocks::ObjectHandle{}};
            if (!child.levels.TryPushBack(3) || !child.levels.TryPushBack(-4) || !child.path.TryPushBack(rocks::Vec3(1.0f, 2.0f, 3.0f)) ||
                !transaction.AssignReferences(thing.Value(), child.links, links) || !transaction.AssignElements(thing.Value(), child.sockets, 1) ||
                !child.sockets[0].name.TryAssign("hand") ||
                !transaction.SetElementReference(thing.Value(), child.sockets, 0, child.sockets[0].target, second.Value()) ||
                !transaction.AssignElements(thing.Value(), child.fixtureSlots, 1) || !child.fixtureSlots[0].name.TryAssign("fixture") ||
                !transaction.SetElementReference(thing.Value(), child.fixtureSlots, 0, child.fixtureSlots[0].material, third.Value())) {
                return 9;
            }

            auto root = transaction.Commit();
            if (!root) {
                return 10;
            }

            if (!EditInheritedFields(allocator, types, source, root.Value().Handle(), first.Value())) {
                return 17;
            }

            auto bytes = rocks::SaveObjectGraph(allocator, source, source.OwnerAccess(), root.Value().Handle());
            if (!bytes) {
                return 11;
            }

            auto loaded = rocks::LoadObjectGraph(allocator, target, types, target.OwnerAccess(), bytes.Value().View());
            if (!loaded) {
                return 12;
            }

            {
                auto borrowed = target.Resolve<sample::FixtureChild>(target.OwnerAccess(), loaded.Value().Handle());
                if (!borrowed) {
                    return 13;
                }

                auto restored = borrowed.Value().Get();
                if (!restored) {
                    return 13;
                }

                // levels는 경로로 [3, -9]를 만든 뒤 앞 원소를 지웠고, links[1]은 links[0]과 같은 Node를 가리키게 바꿨다.
                const sample::FixtureChild& copy = *restored.Value();
                if (copy.levels.Size() != 1 || copy.levels[0] != -9 || copy.path.Size() != 2 || copy.path[0].z != 3.0f ||
                    copy.path[1].x != 7.0f || copy.path[1].y != 0.0f || copy.offset.y != 2.5f || copy.links.Size() != 2 ||
                    copy.links[0] == rocks::ObjectHandle{} || copy.links[1] != copy.links[0] || copy.sockets.Size() != 1 ||
                    copy.sockets[0].name.View() != rocks::StringView("path hand") || copy.sockets[0].target.Handle() == rocks::ObjectHandle{} ||
                    copy.fixtureSlots.Size() != 1 || copy.fixtureSlots[0].name.View() != rocks::StringView("path fixture") ||
                    copy.fixtureSlots[0].material.Handle() == rocks::ObjectHandle{}) {
                    return 14;
                }
            }

            // 복원한 그래프를 다시 저장한 byte가 경로로 편집해 저장한 byte와 같다.
            auto resaved = rocks::SaveObjectGraph(allocator, target, target.OwnerAccess(), loaded.Value().Handle());
            if (!resaved || !SameBytes(bytes.Value().View(), resaved.Value().View())) {
                return 18;
            }

            if (!target.Collect(target.OwnerAccess()) || target.Stats().liveObjects != 4) {
                return 15;
            }

            return 0;
        }

        int SaveAndLoadArrays(rocks::Allocator& allocator, rocks::TypeRegistry& types) {
            rocks::ObjectRegistry source(allocator, types, {0x5347, 1});
            rocks::ObjectRegistry target(allocator, types, {0x5347, 2});
            const int status = RoundTripArrays(allocator, types, source, target);
            const bool closed = source.Shutdown(source.OwnerAccess()) && target.Shutdown(target.OwnerAccess());
            return status != 0 ? status : closed ? 0 : 16;
        }

        // 게임 등록 함수(모듈 생성 헤더에 선언, 게임의 모듈 생성 소스에 정의)가 GameCore와 SDK 모듈(ReflectionTestFixtures)의
        // RegisterModuleTypes를 먼저 부르고 — SDK 모듈의 정의는 SDK 라이브러리에서 링크된다 — 게임 타입의 schema가 두 모듈 타입의 상속
        // 필드와 SDK 타입을 가리키는 참조 대상 ID를 담는다. 타입의 GeneratedType은 그 타입의 생성 헤더로 본다.
        int main() {
            if (!HasSdkEngineVersion()) {
                return 19;
            }

            rocks::SystemAllocator allocator;
            rocks::TypeRegistry types(allocator);
            rocks::ModuleRegistration registration(types, allocator);
            if (!rocks::generated::SampleGame::RegisterModuleTypes(registration)) {
                return 1;
            }
            const rocks::TypeId base = rocks::TypeIdOf<rocks::reflection_fixture::Base>();
            const rocks::TypeId core = rocks::TypeIdOf<sample::CoreThing>();
            auto child = types.Acquire(rocks::TypeIdOf<sample::FixtureChild>());
            if (!types.Acquire(base) || !child || !child.Value().IsA(core) || !child.Value().IsA(base)) {
                return 2;
            }
            // 필드는 상속 포함 안정 ID 순이다. 상속 필드는 CoreThing schema와 같은 ID로, 자기 필드는 SDK 타입을 가리킨다.
            const auto& schema = child.Value().Schema();
            const auto& inherited = rocks::TypeOf<sample::CoreThing>().fields;
            if (schema.baseType != core || schema.fields.Size() != inherited.Size() + 1) {
                return 3;
            }
            auto find = [&](const rocks::Guid& id) noexcept -> const rocks::FieldSchema* {
                for (const auto& field : schema.fields) {
                    if (field.id == id) {
                        return &field;
                    }
                }
                return nullptr;
            };
            for (const auto& field : inherited) {
                if (!find(field.id)) {
                    return 4;
                }
            }
            // SDK의 CoreTypeBindings가 Core 값 타입을 먼저 등록하고, GameCore의 rocks::Vec3 필드가 그 struct를 가리킨다.
            const rocks::TypeId vec3 = rocks::TypeIdOf<rocks::Vec3>();
            if (!types.AcquireValueType(vec3, rocks::TypeKind::Struct)) {
                return 6;
            }
            bool vectorField = false;
            for (const auto& field : inherited) {
                vectorField = vectorField || (field.value.kind == rocks::ValueKind::Struct && field.value.type == vec3);
            }
            if (!vectorField) {
                return 7;
            }

            bool nodeReference = false;
            for (const auto& field : schema.fields) {
                nodeReference = nodeReference || field.value.type == rocks::TypeIdOf<rocks::reflection_fixture::Node>();
            }

            if (!nodeReference) {
                return 5;
            }

            return SaveAndLoadArrays(allocator, types);
        }

        """.Replace("ROCKS_SDK_ENGINE_VERSION", $"{engineVersion.Major}, {engineVersion.Minor}, {engineVersion.Patch}", StringComparison.Ordinal));
    var coreManifest = Path.Combine(reflectionGame, "Core/GameCore.rocksids.json");
    var coreIds = await Ids("add", "--manifest", coreManifest, "--type", "sample::CoreThing", "--field", "sample::CoreThing::level",
        "--field", "sample::CoreThing::offset", "--field", "sample::CoreThing::levels", "--field", "sample::CoreThing::links",
        "--field", "sample::CoreThing::path", "--field", "sample::CoreThing::sockets", "--field", "sample::CoreThing::fixtureSlots", "--type", "sample::Socket",
        "--field", "sample::Socket::target", "--field", "sample::Socket::name", "--type", "sample::Extra");
    Require(coreIds.ExitCode == 0, "Could not register the GameCore fixture identities: " + coreIds.StdErr);
    var fixtureIds = await Ids("add", "--manifest", Path.Combine(reflectionGame, "Source/SampleGame/SampleGame.rocksids.json"),
        "--type", "sample::FixtureChild", "--field", "sample::FixtureChild::link");
    Require(fixtureIds.ExitCode == 0, "Could not register the SDK descriptor fixture identities: " + fixtureIds.StdErr);
    Task<ProcessResult> ReflectionGame() => Cli("game", "--sdk", reflectionSdk, "--project", reflectionGame, "--configuration", "Debug");
    var reflectionBuilt = await ReflectionGame();
    Require(reflectionBuilt.ExitCode == 0, "Game importing an SDK descriptor failed: " + reflectionBuilt.StdOut + reflectionBuilt.StdErr);
    var reflectionResult = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(reflectionOutput, "action-report.json")))!;
    Require(reflectionResult.Succeeded && reflectionResult.Actions.All(action => action.Module is "SampleGame" or "SampleGameLaunch" or "GameCore" || action.Kind == "Pch"),
        "Game importing an SDK descriptor compiled an SDK module");
    Require(!Directory.Exists(Path.Combine(reflectionOutput, "Generated/ReflectionTestFixtures")) &&
        !Directory.Exists(Path.Combine(reflectionOutput, "Generated/CoreTypeBindings")),
        "Game build regenerated the SDK module's metadata");
    // 게임의 두 메타데이터 모듈은 자기 모듈 생성 소스를 내고 컴파일한다: 라이브러리 GameCore·SampleGame은 각자
    // archive로. 손으로 쓴 소스가 없는 GameCore도 그래서 archive(ModuleOutputs)가 된다.
    foreach (string module in new[] { "GameCore", "SampleGame" })
    {
        Require(File.Exists(Path.Combine(reflectionOutput, "Generated", module, "Source", module + ".module.generated.cpp")),
            $"Game build did not generate the {module} module generated source");
    }

    Require(File.Exists(Path.Combine(reflectionOutput, "Generated/GameCore/Source/Public/GameCore/CoreThing.generated.cpp")) &&
        File.Exists(Path.Combine(reflectionOutput, "Generated/SampleGame/Source/Public/FixtureChild.generated.cpp")),
        "Game build did not generate the per-header generated sources");

    Require(reflectionResult.ModuleOutputs.ContainsKey("GameCore") &&
        reflectionResult.Actions.Any(action => action.Module == "GameCore" && action.Kind == "Archive" && action.Executed),
        "A game module with only reflection headers was not built into an archive");
    // 리플렉션 헤더만 가진 모듈도 진입점 모듈이다(Docs/Design/ModuleLoader 3.10절): 게임 모듈 GameCore는 빌드가 만든 진입점 TU를
    // 받고, SDK의 두 메타데이터 모듈은 SDK 라이브러리에 든 진입점으로 모듈 표에 든다.
    string reflectionTable = File.ReadAllText(Path.Combine(reflectionOutput, "GeneratedSources/SampleGameLaunch/SampleGameLaunch.ModuleTable.cpp"));
    Require(File.Exists(Path.Combine(reflectionOutput, "GeneratedSources/GameCore/GameCore.ModuleEntry.cpp")) &&
        new[] { "GameCore", "ReflectionTestFixtures", "CoreTypeBindings" }.All(name => reflectionTable.Contains("RocksModuleEntry_" + name, StringComparison.Ordinal)),
        "Modules with only reflection generated sources must be entry modules in the module table:\n" + reflectionTable);
    var reflectionRun = await ProcessRunner.RunAsync(new(reflectionResult.ModuleOutputs["SampleGameLaunch"], [], reflectionGame, toolchain.Environment));
    // 19는 주입한 엔진 버전이 SDK manifest의 EngineVersion과 다르다는 뜻이다.
    Require(reflectionRun.ExitCode == 0, $"SDK descriptor import runtime check failed with exit code {reflectionRun.ExitCode}");

    // 메타 증분 on(기본 — Docs/Design/BuildReuse 2.7절 BR25): 바뀐 것 없는 다시 빌드는 메타 action을 모두 건너뛰고 게시본을 다시 쓰지 않는다.
    // 요약의 action 수에는 판정 대상이 아닌 게시 보고(`meta-publish` — 건너뛴 모듈은 게시하지 않지만 보고 줄은 늘 있다)가 하나 들어
    // 있어 건너뛴 수가 하나 적다. 아래 시험들(헤더를 바꾼 뒤 다시 빌드)이 바뀐 모듈만 다시 생성하는 경로를 덮는다.
    string skipProbe = Path.Combine(reflectionOutput, "Generated/GameCore/Source/Public/GameCore/CoreThing.generated.cpp");
    DateTime skipProbeTime = File.GetLastWriteTimeUtc(skipProbe);
    var unchanged = await ReflectionGame();
    var skipSummary = System.Text.RegularExpressions.Regex.Match(unchanged.StdOut, @"Rocks metadata: (\d+) actions; (\d+) up to date \(skipped\)");
    Require(unchanged.ExitCode == 0 && skipSummary.Success &&
        int.Parse(skipSummary.Groups[2].Value, System.Globalization.CultureInfo.InvariantCulture) ==
        int.Parse(skipSummary.Groups[1].Value, System.Globalization.CultureInfo.InvariantCulture) - 1,
        "An unchanged rebuild did not skip every metadata action: " + unchanged.StdOut);
    Require(File.GetLastWriteTimeUtc(skipProbe) == skipProbeTime, "A skipped metadata module republished its generated source");
    // 메타 보고 형식 판 2는 모듈 DAG 임계 경로를 싣는다(Docs/Design/MetaCompilerSpeed.ko.md MCS0). 모두 건너뛰면 길이는 0이고, 경로는 실행 차례로
    // 앞선 모듈 하나다(같은 길이면 앞선 모듈).
    var metaReport = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(Path.Combine(reflectionOutput, "Metadata/meta-report.json")))!;
    Require(metaReport["format"]!.GetValue<int>() == 2 && metaReport["criticalPath"]?["milliseconds"]?.GetValue<long>() == 0 &&
        metaReport["criticalPath"]!["modules"]!.AsArray().Count == 1, "meta-report.json lacks the format 2 critical path: " + metaReport.ToJsonString());
    // 다시 만들 모듈이 없으면 게시본을 stage로 옮기지 않는다(Docs/Design/BuildReuse 2.7절 9항).
    System.Text.Json.Nodes.JsonNode MetaModule(string module) =>
        System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(Path.Combine(reflectionOutput, "Metadata/meta-report.json")))!["modules"]!.AsArray()
            .Single(entry => entry!["action"]!.GetValue<string>() == "meta:" + module)!;
    Require(MetaModule("GameCore")["copyMilliseconds"] is null && MetaModule("SampleGame")["copyMilliseconds"] is null,
        "An unchanged rebuild copied published metadata into the stage: " + metaReport.ToJsonString());
    // 임계 경로 계산: A→B→C(5+1+2)가 홀로 선 D(7)보다 길다. 같은 길이의 선행 모듈은 실행 차례가 앞선 쪽이다. 차례가 위상 순서가 아니면 오류다.
    var criticalWeights = new Dictionary<string, long> { ["A"] = 5, ["B"] = 1, ["C"] = 2, ["D"] = 7 };
    var critical = MetadataActions.CriticalPath(["A", "B", "C", "D"],
        new Dictionary<string, IReadOnlyList<string>> { ["B"] = ["A"], ["C"] = ["B", "A"] }, name => criticalWeights[name]);
    Require(critical.Milliseconds == 8 && string.Join(">", critical.Modules) == "A>B>C", "critical path: " + string.Join(">", critical.Modules));
    var criticalTie = MetadataActions.CriticalPath(["A", "B", "C"], new Dictionary<string, IReadOnlyList<string>> { ["C"] = ["B", "A"] }, _ => 1);
    Require(criticalTie.Milliseconds == 2 && string.Join(">", criticalTie.Modules) == "A>C", "critical path tie: " + string.Join(">", criticalTie.Modules));
    bool outOfOrder = false;
    try
    {
        MetadataActions.CriticalPath(["B", "A"], new Dictionary<string, IReadOnlyList<string>> { ["B"] = ["A"] }, _ => 1);
    }
    catch (InvalidOperationException)
    {
        outOfOrder = true;
    }

    Require(outOfOrder, "a dependency ordered after its consumer must be rejected");

    // 상위 모듈(SampleGame)이 실패하면 하위 모듈(GameCore)의 새 생성물도 게시하지 않는다.
    var coreGenerated = Path.Combine(reflectionOutput, "Generated/GameCore/Public/GameCore/CoreThing.generated.h");
    var coreDescriptor = Path.Combine(reflectionOutput, "Metadata/GameCore.rocksmeta.json");
    string coreGeneratedHash = Hashing.Sha256File(coreGenerated);
    // 필드를 더하면 descriptor와 타입별 생성 소스(스키마 표·등록)가 바뀐다. 타입별 생성 헤더(선언·컴파일 타임 형질)는 그대로일 수 있다
    // (Docs/Design/ReflectionGeneratedSources.ko.md 5절).
    var coreGeneratedSource = Path.Combine(reflectionOutput, "Generated/GameCore/Source/Public/GameCore/CoreThing.generated.cpp");
    string coreGeneratedSourceHash = Hashing.Sha256File(coreGeneratedSource);
    string coreDescriptorHash = Hashing.Sha256File(coreDescriptor);
    File.WriteAllText(coreHeader, coreHeaderText.Replace("rocks::int32 level = 1;", "rocks::int32 level = 1;\n    ROCKS_PROPERTY() rocks::int32 rank = 0;", StringComparison.Ordinal));
    var rankIds = await Ids("add", "--manifest", coreManifest, "--field", "sample::CoreThing::rank");
    Require(rankIds.ExitCode == 0, "Could not register the GameCore rank identity: " + rankIds.StdErr);
    File.WriteAllText(childHeader, childHeaderText.Replace("ROCKS_PROPERTY()", "ROCKS_PROPERTY(NoSuchSpecifier)", StringComparison.Ordinal));
    var upperFailed = await ReflectionGame();
    Require(upperFailed.ExitCode != 0 && upperFailed.StdErr.Contains("RMC2000", StringComparison.Ordinal),
        "Invalid dependent module metadata was accepted: " + upperFailed.StdErr);
    Require(Hashing.Sha256File(coreGenerated) == coreGeneratedHash && Hashing.Sha256File(coreGeneratedSource) == coreGeneratedSourceHash &&
        Hashing.Sha256File(coreDescriptor) == coreDescriptorHash,
        "A failed dependent module published its dependency's staged metadata");
    File.WriteAllText(childHeader, childHeaderText);
    Require((await ReflectionGame()).ExitCode == 0, "Game did not recover after the dependent module metadata failure");
    Require(Hashing.Sha256File(coreGeneratedSource) != coreGeneratedSourceHash && Hashing.Sha256File(coreDescriptor) != coreDescriptorHash,
        "GameCore metadata change was not published after recovery");

    // 본문 계약 위반(리플렉션 클래스의 noexcept가 아닌 생성자)은 생성 헤더만 보는 게시 전 검증을 지나 빌드의 생성 소스 compile action에서
    // 실패한다. Rocks.Build가 컴파일러 출력 뒤에 RMC3000 안내를 붙이고, --verify-metadata-sources on으로 다시 돌리면 메타 단계가 게시
    // 전에 원본 선언과 함께 거부한다(Docs/Design/ReflectionGeneratedSources.ko.md 7절).
    File.WriteAllText(childHeader, childHeaderText.Replace("noexcept : CoreThing(allocator)", ": CoreThing(allocator)", StringComparison.Ordinal));
    var bodyRejected = await ReflectionGame();
    Require(bodyRejected.ExitCode != 0 &&
        bodyRejected.StdErr.Contains("note: RMC3000: generated metadata contract rejected by Clang (reflection generated source of module 'SampleGame')", StringComparison.Ordinal) &&
        bodyRejected.StdErr.Contains("--verify-metadata-sources on", StringComparison.Ordinal) &&
        bodyRejected.StdErr.Contains("FixtureChild.generated.cpp", StringComparison.Ordinal),
        "A generated body contract violation did not fail the build with the RMC3000 note: " + bodyRejected.StdOut + bodyRejected.StdErr);
    var bodyVerified = await Cli("game", "--sdk", reflectionSdk, "--project", reflectionGame, "--configuration", "Debug", "--verify-metadata-sources", "on");
    Require(bodyVerified.ExitCode != 0 && bodyVerified.StdErr.Contains("error RMC3000", StringComparison.Ordinal) &&
        bodyVerified.StdErr.Contains("sample::FixtureChild", StringComparison.Ordinal) &&
        !bodyVerified.StdOut.Contains("Native build:", StringComparison.Ordinal),
        "--verify-metadata-sources on did not reject the generated body contract violation before the native build: " + bodyVerified.StdOut + bodyVerified.StdErr);
    File.WriteAllText(childHeader, childHeaderText);
    Require((await ReflectionGame()).ExitCode == 0, "Game did not recover after the generated body contract failure");
    // 위쪽 모듈만 다시 만들면 건너뛴 의존 모듈의 게시본을 그때 stage로 옮긴다. 그렇게 만든 기록은 다음 빌드에서 그대로 맞는다.
    Require(MetaModule("GameCore")["skipped"]?.GetValue<bool>() == true && MetaModule("GameCore")["copyMilliseconds"] is not null &&
        MetaModule("SampleGame")["skipped"] is null, "Regenerating SampleGame did not stage the published metadata of GameCore");
    Require((await ReflectionGame()).ExitCode == 0 && MetaModule("SampleGame")["skipped"]?.GetValue<bool>() == true &&
        MetaModule("GameCore")["copyMilliseconds"] is null, "The record made from staged published metadata did not match in the next build");

    // 건너뛰려던 모듈의 게시본이 없거나 깨졌으면 옛 기록으로 건너뛰지 않고 다시 만들어 같은 내용을 게시한다. 소비 모듈도 함께 다시 만들게 해,
    // 깨진 게시본이 stage로 옮겨져 쓰이지 않는 것까지 본다(Docs/Design/BuildReuse 2.7절 9항).
    (string Path, bool Missing)[] damagedOutputs =
    [
        (coreDescriptor, true), (Path.Combine(reflectionOutput, "Metadata/GameCore" + MetadataModule.BindingSchemaSuffix), false),
        (Path.Combine(reflectionOutput, "Metadata/GameCore" + MetadataModule.InventorySuffix), true), (coreGenerated, false), (coreGeneratedSource, true)
    ];
    foreach ((string published, bool missing) in damagedOutputs)
    {
        string publishedHash = Hashing.Sha256File(published);
        if (missing)
        {
            File.Delete(published);
        }
        else
        {
            File.AppendAllText(published, "damaged");
        }

        string damage = (missing ? "missing " : "damaged ") + Path.GetFileName(published);
        File.WriteAllText(childHeader, childHeaderText + "// " + damage + "\n");
        var repaired = await ReflectionGame();
        Require(repaired.ExitCode == 0, $"Game did not recover from a {damage}: " + repaired.StdOut + repaired.StdErr);
        Require(MetaModule("GameCore")["skipped"] is null && MetaModule("SampleGame")["skipped"] is null && Hashing.Sha256File(published) == publishedHash,
            $"A {damage} was kept instead of being generated again: " + MetaModule("GameCore").ToJsonString());
    }

    File.WriteAllText(childHeader, childHeaderText);
    Require((await ReflectionGame()).ExitCode == 0, "Game did not recover after the damaged metadata checks");

    // 지운 리플렉션 헤더의 생성물은 게시 트랜잭션이 지운다(ID는 은퇴시켜 예약한다). 생성 소스 루트(Source)의 잉여 파일도 같은
    // 트랜잭션이 지운다.
    var extraGenerated = Path.Combine(reflectionOutput, "Generated/GameCore/Public/GameCore/Extra.generated.h");
    Require(File.Exists(extraGenerated), "GameCore Extra metadata was not generated");
    var leftoverSource = Path.Combine(reflectionOutput, "Generated/GameCore/Source/Removed.generated.cpp");
    File.WriteAllText(leftoverSource, "#error leftover generated source\n");
    File.Delete(Path.Combine(reflectionGame, "Core/Public/GameCore/Extra.h"));
    var extraRetired = await Ids("retire", "--manifest", coreManifest, "--kind", "type", "--name", "sample::Extra");
    Require(extraRetired.ExitCode == 0, "Could not retire the GameCore Extra identity: " + extraRetired.StdErr);
    Require((await ReflectionGame()).ExitCode == 0, "Game failed after removing a reflection header");
    Require(!File.Exists(extraGenerated), "Generated header of a removed reflection header was not deleted");
    Require(!File.Exists(leftoverSource) && File.Exists(Path.Combine(reflectionOutput, "Generated/GameCore/Source/GameCore.module.generated.cpp")),
        "A leftover file in the generated source root was not deleted by the publish transaction");
    Require(!Directory.Exists(Path.Combine(reflectionOutput, ".metadata-backup")), "Metadata publication left backup files");
    Pass("sdk-descriptor-import-and-module-chain", timer.Elapsed);

    timer.Restart();
    var evidencePath = Path.Combine(output, "game-build-evidence.json");
    InstalledSdk.BeginGameEvidence(output, sdk, game);
    using (var running = JsonDocument.Parse(File.ReadAllText(evidencePath)))
    {
        Require(running.RootElement.GetProperty("status").GetString() == "RUNNING", "Old game PASS remained when new execution began");
    }

    Require((await Game()).ExitCode == 0, "Game did not finish after interrupted marker");
    using (var completed = JsonDocument.Parse(File.ReadAllText(evidencePath)))
    {
        Require(completed.RootElement.GetProperty("status").GetString() == "PASS", "Game completion did not replace RUNNING marker");
        Require(completed.RootElement.GetProperty("toolchainVerified").GetBoolean() == toolchain.ToolchainVerified,
            "Game evidence does not record whether the toolchain is verified: " + completed.RootElement.GetRawText());
    }

    // --require-verified-toolchain on: SDK 도구의 표로 확인한다. 검증한 도구 모음이면 빌드하고, 아니면 FAIL evidence를 남기고 실패한다.
    var strict = await Cli("game", "--sdk", sdk, "--project", game, "--configuration", "Debug", "--require-verified-toolchain", "on");
    using (var strictEvidence = JsonDocument.Parse(File.ReadAllText(evidencePath)))
    {
        string strictStatus = strictEvidence.RootElement.GetProperty("status").GetString()!;
        Require(toolchain.ToolchainVerified
                ? strict.ExitCode == 0 && strictStatus == "PASS"
                : strict.ExitCode != 0 && strictStatus == "FAIL" && strict.StdErr.Contains("accepts only verified toolchains", StringComparison.Ordinal),
            $"game --require-verified-toolchain on did not follow the toolchain table (verified={toolchain.ToolchainVerified}): " + strict.StdErr);
    }

    Require((await Game()).ExitCode == 0, "Game did not build after the verified toolchain check");

    Pass("game-running-evidence-and-completion", timer.Elapsed);

    // 빌드 방식 옵션(--unity·--pch·--adaptive)은 on|off만 받고, 틀린 값은 출력을 건드리기 전에 거부한다. 검증 변형(--unity off)은 같은
    // 출력에서 다른 object 변형 디렉터리를 쓴다.
    timer.Restart();
    var invalidMode = await Cli("game", "--sdk", sdk, "--project", game, "--configuration", "Debug", "--unity", "maybe");
    Require(invalidMode.ExitCode != 0 && invalidMode.StdErr.Contains("unity must be on or off", StringComparison.Ordinal),
        "An invalid --unity value was accepted: " + invalidMode.StdErr);
    var verification = await Cli("game", "--sdk", sdk, "--project", game, "--configuration", "Debug", "--unity", "off", "--adaptive", "off");
    Require(verification.ExitCode == 0 && verification.StdOut.Contains("unity-batches=0", StringComparison.Ordinal) &&
        Directory.Exists(Path.Combine(output, "obj/SampleGame/u0p1")) && Directory.Exists(Path.Combine(output, "obj/SampleGame/u1p1")),
        "The verification variant (--unity off) did not build into its own object directory: " + verification.StdOut + verification.StdErr);
    Require((await Game()).ExitCode == 0, "Game did not build after the verification variant");
    Pass("game-build-mode-options-and-verification-variant", timer.Elapsed);

    timer.Restart();
    var invalidOutput = await Cli("game", "--sdk", sdk, "--project", game, "--configuration", "Debug", "--output", game);
    Require(invalidOutput.ExitCode != 0 && !File.Exists(Path.Combine(game, "action-report.json")),
        "Output overlapping project was accepted or wrote into the source root");
    Pass("game-source-output-overlap", timer.Elapsed);

    timer.Restart();
    var gameSnapshot = GameInputSnapshot.Capture(game, output, sdk, []);
    var reportPath = Path.Combine(output, "action-report.json");
    AtomicFile.WriteIfChanged(reportPath, JsonSerializer.Serialize(initial with { Succeeded = false, Failure = "current run pending" }));
    var changedSource = Path.Combine(game, "Source/SampleGame/GameObject.h");
    var oldSource = File.ReadAllText(changedSource);
    try
    {
        File.WriteAllText(changedSource, oldSource.Replace("\"Health\"", "\"Renamed health\"", StringComparison.Ordinal));
        try
        {
            InstalledSdk.PublishVerifiedGameResult(sdk, NativeConfiguration.Debug, toolchain, game, output,
                gameSnapshot, gameSnapshot, [], initial);
            throw new InvalidOperationException("Changed metadata input was accepted");
        }
        catch (InvalidOperationException error) when (error.Message.Contains("Game inputs changed", StringComparison.Ordinal)) { }

        Require(!ReadActionReport().Succeeded, "Input mutation published a successful action report");
    }
    finally
    {
        File.WriteAllText(changedSource, oldSource);
    }

    Pass("game-input-mutation-does-not-publish-success", timer.Elapsed);
    timer.Restart();
    Require((await Game()).ExitCode == 0, "No-op game build failed");
    Require(ReadActionReport().ExecutedActions == 0, "No-op game recompiled/relinked native actions");
    Pass("game-no-op", timer.Elapsed);

    timer.Restart();
    File.AppendAllText(Path.Combine(game, "Source/SampleGameLaunch/Main.cpp"), "\nint RocksBuildGameMarker() noexcept { return 123; }\n");
    Require((await Game()).ExitCode == 0, "Game source edit build failed");
    var edited = ReadActionReport();
    // Main.cpp, BuildInfo 생성 TU(도구 빌드 ID가 바뀜), link.
    Require(edited.ExecutedActions == 3 && edited.Actions.Where(action => action.Executed).All(action => action.Module == "SampleGameLaunch"),
        "Game edit must compile one game source and the BuildInfo TU and relink without engine actions");
    Require(originalFiles.All(pair => Hashing.Sha256File(pair.Key) == pair.Value), "Game build modified installed SDK");
    Pass("game-edit-engine-reuse", timer.Elapsed);

    timer.Restart();
    // Sparks compile action(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.89절): SDK는 SparksCli와 변형별 엔진 schema를 싣는다. 패키지 없는 게임은
    // Info 줄 하나만 더하고, 발급 대기가 있는 패키지는 game이 게시 뒤에 발급해 PASS한다(리뷰 M2). sparks 명령은 native 빌드 없이 같은 출력을 쓴다.
    Require(File.Exists(SparksCompileRunner.SdkTool(sdk)), "SDK does not carry the Sparks compiler at " + SparksCompileRunner.SdkTool(sdk));
    Require(File.Exists(Path.Combine(SparksCompileRunner.SdkSchemaFolder(sdk, NativeConfiguration.Debug, SdkVariant.Game), "CoreTypeBindings.sparkbind.json")),
        "SDK does not carry the Debug Sparks binding schema of CoreTypeBindings");
    var withoutPackages = await Game();
    Require(withoutPackages.ExitCode == 0 && withoutPackages.StdOut.Contains($"Sparks: no packages in {game}", StringComparison.Ordinal),
        "A game without Sparks packages must build and note it: " + withoutPackages.StdOut + withoutPackages.StdErr);
    string scripts = Path.Combine(game, "Scripts");
    File.WriteAllText(Path.Combine(Directory.CreateDirectory(scripts).FullName, "SparksPackage.json5"), "{ name: \"Game\", sparks: 1, profile: \"core\" }\n");
    File.WriteAllText(Path.Combine(scripts, "Shapes.spark"), "struct Point {\n    var X: int = 0;\n}\n\nenum Side { Left, Right }\n");
    try
    {
        var issued = await Game();
        Require(issued.ExitCode == 0 && issued.StdOut.Contains("Game.rocksids.json: 5 new, 0 renamed", StringComparison.Ordinal) &&
            issued.StdOut.Contains("Sparks: wrote 1 of 1 modules, program changed, ", StringComparison.Ordinal),
            "game must issue the pending Sparks IDs after publishing: " + issued.StdOut + issued.StdErr);
        Require(File.Exists(SparksCompileRunner.ProgramFile(output)) && File.Exists(Path.Combine(scripts, "Game.rocksids.json")),
            "game did not write the Sparks program and ID manifest");
        var keptProgram = await Game();
        Require(keptProgram.ExitCode == 0 && keptProgram.StdOut.Contains("Sparks: wrote 0 of 1 modules, program unchanged, ", StringComparison.Ordinal),
            "A second game build must keep the Sparks program: " + keptProgram.StdOut + keptProgram.StdErr);
        var saved = await Tool("sparks", "--project", game, "--sdk", sdk, "--configuration", "Debug");
        Require(saved.ExitCode == 0 && saved.StdOut.Contains("Sparks: wrote 0 of 1 modules, program unchanged, ", StringComparison.Ordinal) &&
            !saved.StdOut.Contains("[Compile]", StringComparison.Ordinal), "The sparks command must compile without a native build: " + saved.StdOut + saved.StdErr);
    }
    finally
    {
        Directory.Delete(scripts, recursive: true);
    }

    var emptied = await Game();
    Require(emptied.ExitCode == 0 && emptied.StdOut.Contains("Sparks: wrote 0 of 0 modules, program changed, ", StringComparison.Ordinal),
        "Removing every Sparks package must empty the program: " + emptied.StdOut + emptied.StdErr);
    Pass("game-sparks-compile", timer.Elapsed);

    timer.Restart();
    // 모듈 소유 메타데이터: 잘못된 선언은 메타 생성 전에 명확한 진단으로 거부하고 기존 생성물을 바꾸지 않는다.
    var moduleRulesPath = Path.Combine(game, "Source/SampleGame/SampleGame.Build.cs");
    var validModuleRules = File.ReadAllText(moduleRulesPath);
    var generatedHeader = Path.Combine(output, "Generated/SampleGame/Public/GameObject.generated.h");
    var validGeneratedHash = Hashing.Sha256File(generatedHeader);
    var manifestPath = Path.Combine(game, "Source/SampleGame/SampleGame.rocksids.json");
    var movedManifest = manifestPath + ".moved";
    try
    {
        // 리플렉션 표지를 떼면(헤더 목록이 비면) 활성 항목이 남은 명세가 고아가 된다(RMC2102). 표지가 주석 안에만 있으면 표지가 아니다.
        var gameHeaderPath = Path.Combine(game, "Source/SampleGame/GameObject.h");
        var validGameHeader = File.ReadAllText(gameHeaderPath);
        var unmarked = validGameHeader.Replace("\nROCKS_CLASS(", "\n// ROCKS_CLASS(", StringComparison.Ordinal);
        Require(unmarked != validGameHeader, "Game header fixture no longer matches (ROCKS_CLASS markup)");
        File.WriteAllText(gameHeaderPath, unmarked);
        var rejected = await Game();
        File.WriteAllText(gameHeaderPath, validGameHeader);
        Require(rejected.ExitCode != 0 && (rejected.StdOut + rejected.StdErr).Contains("RMC2102", StringComparison.Ordinal),
            "Orphan identity manifest with active entries was not rejected: " + rejected.StdErr);
        Require(Hashing.Sha256File(generatedHeader) == validGeneratedHash, "Orphan manifest rejection modified generated output");

        // 모듈 규칙은 Metadata 목록을 쓰지 않는다(빌드가 찾는다 — 1.10절).
        var declared = validModuleRules.Replace("        ModuleDirectory = \"Source/SampleGame\"", "        Metadata = [\"GameObject.h\"],\n        ModuleDirectory = \"Source/SampleGame\"", StringComparison.Ordinal);
        Require(declared != validModuleRules, "Module rule fixture no longer matches (ModuleDirectory)");
        File.WriteAllText(moduleRulesPath, declared);
        rejected = await Game();
        Require(rejected.ExitCode != 0 && (rejected.StdOut + rejected.StdErr).Contains("module rules do not declare Metadata", StringComparison.Ordinal),
            "A Metadata list in module rules was not rejected: " + rejected.StdErr);
        Require(Hashing.Sha256File(generatedHeader) == validGeneratedHash, "Rejected Metadata list published metadata");

        // 리플렉션 헤더가 있는데 명세가 없으면 RMC2100이다.
        File.WriteAllText(moduleRulesPath, validModuleRules);
        File.Move(manifestPath, movedManifest);
        rejected = await Game();
        Require(rejected.ExitCode != 0 && (rejected.StdOut + rejected.StdErr).Contains("RMC2100", StringComparison.Ordinal),
            "Missing module identity manifest was not rejected: " + rejected.StdErr);
        Require(Hashing.Sha256File(generatedHeader) == validGeneratedHash, "Missing manifest modified generated output");
    }
    finally
    {
        File.WriteAllText(moduleRulesPath, validModuleRules);
        if (File.Exists(movedManifest))
        {
            File.Move(movedManifest, manifestPath, true);
        }
    }

    Require((await Game()).ExitCode == 0, "Game did not recover after correcting module metadata ownership");
    Pass("metadata-module-ownership", timer.Elapsed);
    timer.Restart();
    var incompatible = await Cli("game", "--sdk", sdk, "--project", game, "--configuration", "Release");
    Require(incompatible.ExitCode != 0 && incompatible.StdErr.Contains("The SDK has no Release configuration (it has Debug)", StringComparison.Ordinal),
        "A configuration the SDK does not carry was silently accepted: " + incompatible.StdErr);
    Pass("sdk-configuration-mismatch", timer.Elapsed);

    // 이전 SDK(manifest 버전 7 — 메타데이터 모듈 라이브러리에 진입점이 없고 모듈마다 ReflectionOnlyLibrary 칸이 있다)는 지금 없는 칸이
    // 있어도 알 수 없는 칸 오류가 아니라 버전 불일치로 거부하고, 버전 10인데 EngineVersion이 없거나 칸이 빠진 manifest는 다른 값(저장소
    // Build/Build.version 등)으로 대신하지 않고 다시 내보내라고 거부한다.
    timer.Restart();
    var sdkManifestPath = Path.Combine(sdk, "rocks-sdk.json");
    var sdkManifestBytes = File.ReadAllBytes(sdkManifestPath);
    var sdkManifestText = File.ReadAllText(sdkManifestPath);
    Require(sdkManifestText.Contains($"\"Version\": {InstalledSdk.ManifestVersion},", StringComparison.Ordinal), "SDK manifest is not the current version:\n" + sdkManifestText);
    SetReadOnly(sdkManifestPath, false);
    try
    {
        var previousManifest = System.Text.Json.Nodes.JsonNode.Parse(sdkManifestText)!.AsObject();
        previousManifest["Version"] = 7;
        foreach (System.Text.Json.Nodes.JsonNode? module in previousManifest["Configurations"]!["Debug"]!["Modules"]!.AsArray())
        {
            module!["ReflectionOnlyLibrary"] = false;
        }

        File.WriteAllText(sdkManifestPath, previousManifest.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        var previous = await Game();
        Require(previous.ExitCode != 0 && previous.StdErr.Contains("SDK manifest version mismatch: 7", StringComparison.Ordinal) &&
            previous.StdErr.Contains("Re-export the SDK", StringComparison.Ordinal),
            "A version 7 SDK manifest was not rejected with the version mismatch guidance: " + previous.StdErr);
        foreach ((string name, Action<System.Text.Json.Nodes.JsonObject> edit) in new (string, Action<System.Text.Json.Nodes.JsonObject>)[]
                 {
                     ("missing EngineVersion", manifestJson => manifestJson.Remove("EngineVersion")),
                     ("missing Patch", manifestJson => manifestJson["EngineVersion"]!.AsObject().Remove("Patch")),
                     ("0.0 EngineVersion", manifestJson =>
                     {
                         manifestJson["EngineVersion"]!["Major"] = 0;
                         manifestJson["EngineVersion"]!["Minor"] = 0;
                     })
                 })
        {
            var manifestNode = System.Text.Json.Nodes.JsonNode.Parse(sdkManifestText)!.AsObject();
            edit(manifestNode);
            File.WriteAllText(sdkManifestPath, manifestNode.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
            var rejected = await Game();
            Require(rejected.ExitCode != 0 && rejected.StdErr.Contains("SDK manifest has no valid EngineVersion", StringComparison.Ordinal) &&
                rejected.StdErr.Contains("Re-export", StringComparison.Ordinal), $"An SDK manifest with {name} was not rejected: " + rejected.StdErr);
        }

        // 실행 중 적재 모듈 목록(DynamicModules — Docs/Design/ModuleLoader 3.8절)도 SDK 안의 모듈 이름이어야 하고 칸이 있어야 한다.
        foreach ((string name, Action<System.Text.Json.Nodes.JsonObject> edit, string expected) in
                 new (string, Action<System.Text.Json.Nodes.JsonObject>, string)[]
                 {
                     ("an unknown DynamicModules name", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!["DynamicModules"] =
                         new System.Text.Json.Nodes.JsonArray("MissingDynamicModule"), "unknown dependency 'MissingDynamicModule'"),
                     ("no DynamicModules list", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!.AsObject().Remove("DynamicModules"),
                         "has incomplete declarations"),
                     // 로딩 단계(3.11절)는 이름이어야 하고 칸이 있어야 한다.
                     ("an unknown LoadingPhase name", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!["LoadingPhase"] = "Sometime",
                         "unknown loading phase 'Sometime'"),
                     ("a numeric LoadingPhase", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!["LoadingPhase"] = "3",
                         "unknown loading phase '3'"),
                     ("no LoadingPhase", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!.AsObject().Remove("LoadingPhase"),
                         "has incomplete declarations"),
                     // 모듈 type(Docs/Design/BuildTargets 3.3절 BS2b)도 이름이어야 하고 칸이 있어야 한다.
                     ("an unknown module Type", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!["Type"] = "Tool",
                         "unknown module type 'Tool'"),
                     ("a numeric module Type", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!["Type"] = "1",
                         "unknown module type '1'"),
                     ("no module Type", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!.AsObject().Remove("Type"),
                         "has incomplete declarations"),
                     // 구성별 파일 목록(Docs/Design/ProjectFiles.ko.md 10.3절)은 Configurations/<구성>/ 아래 실제 파일과 같아야 한다.
                     ("a configuration file list without one of its files", manifestJson =>
                         manifestJson["Configurations"]!["Debug"]!["Files"]!.AsArray().RemoveAt(0), "file list does not match Configurations/Debug/"),
                     ("an unknown configuration", manifestJson => manifestJson["Configurations"]!["Fast"] =
                         manifestJson["Configurations"]!["Debug"]!.DeepClone(), "SDK configuration 'Fast' is unknown"),
                     ("a module library outside its configuration", manifestJson => manifestJson["Configurations"]!["Debug"]!["Modules"]![0]!["Libraries"] =
                         new System.Text.Json.Nodes.JsonArray("Tools/Rocks.Build.Cli/Rocks.Build.Cli.dll"), "Unverified SDK library")
                 })
        {
            var manifestNode = System.Text.Json.Nodes.JsonNode.Parse(sdkManifestText)!.AsObject();
            edit(manifestNode);
            File.WriteAllText(sdkManifestPath, manifestNode.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
            var rejected = await Game();
            Require(rejected.ExitCode != 0 && rejected.StdErr.Contains(expected, StringComparison.Ordinal),
                $"An SDK manifest with {name} was not rejected: " + rejected.StdErr);
        }
    }
    finally
    {
        File.WriteAllBytes(sdkManifestPath, sdkManifestBytes);
        SetReadOnly(sdkManifestPath, true);
    }

    Pass("sdk-manifest-version-and-engine-version-required", timer.Elapsed);

    timer.Restart();
    var library = Directory.GetFiles(Path.Combine(sdk, "Configurations", "Debug", "Libraries"))[0];
    SetReadOnly(library, false);
    var original = File.ReadAllBytes(library);
    try
    {
        var mutated = (byte[])original.Clone();
        mutated[0] ^= 0xff;
        File.WriteAllBytes(library, mutated);
        var corruptSnapshot = GameInputSnapshot.Capture(game, output, sdk, []);
        AtomicFile.WriteIfChanged(reportPath, JsonSerializer.Serialize(initial with { Succeeded = false, Failure = "current run pending" }));
        try
        {
            InstalledSdk.PublishVerifiedGameResult(sdk, NativeConfiguration.Debug, toolchain, game, output,
                corruptSnapshot, corruptSnapshot, [], initial);
            throw new InvalidOperationException("Changed SDK was accepted by publication");
        }
        catch (InvalidDataException error) when (error.Message.Contains("changed or missing", StringComparison.Ordinal)) { }

        Require(!ReadActionReport().Succeeded, "SDK mutation published a successful action report");
        var corrupt = await Game();
        Require(corrupt.ExitCode != 0 && corrupt.StdErr.Contains("changed or missing", StringComparison.Ordinal), "SDK library corruption not rejected");
    }
    finally
    {
        File.WriteAllBytes(library, original);
        SetReadOnly(library, true);
    }

    var additional = Path.Combine(sdk, "Headers", "Unexpected.h");
    try
    {
        File.WriteAllText(additional, "#pragma once\n");
        var injected = await Game();
        Require(injected.ExitCode != 0 && injected.StdErr.Contains("inventory changed", StringComparison.Ordinal), "Untracked SDK header not rejected");
    }
    finally
    {
        File.Delete(additional);
    }

    Pass("sdk-content-and-inventory-integrity", timer.Elapsed);

    timer.Restart();
    var header = Path.Combine(game, "Source/SampleGame/GameObject.h");
    var originalHeader = File.ReadAllText(header);
    var generated = Path.Combine(output, "Generated/SampleGame/Public/GameObject.generated.h");
    var generatedHash = Hashing.Sha256File(generated);
    try
    {
        File.WriteAllText(header, originalHeader.Replace("ReadOnly", "ReadOnyl", StringComparison.Ordinal));
        var rejected = await Game();
        Require(rejected.ExitCode != 0 && rejected.StdErr.Contains("ReadOnyl", StringComparison.Ordinal) && rejected.StdErr.Contains("hint:", StringComparison.Ordinal),
            "Author typo lacks an actionable rejection");
        Require(Hashing.Sha256File(generated) == generatedHash, "Failed author validation published partial metadata");
    }
    finally
    {
        File.WriteAllText(header, originalHeader);
    }

    Require((await Game()).ExitCode == 0, "Build failed after correcting the author typo");
    Pass("author-error-and-recovery", timer.Elapsed);

    // 프로젝트 기술자(.rocksproject)가 없거나, 규칙 모듈을 선언하지 않거나, 대상 플랫폼·SDK 엔진 버전과 맞지 않으면 빌드를 시작하지 않는다.
    timer.Restart();
    var descriptor = Path.Combine(game, "SampleGame.rocksproject");
    var descriptorText = File.ReadAllText(descriptor);
    try
    {
        File.Delete(descriptor);
        var missing = await Game();
        Require(missing.ExitCode != 0 && (missing.StdOut + missing.StdErr).Contains("exactly one .rocksproject", StringComparison.Ordinal),
            "Game without a project descriptor was not rejected: " + missing.StdErr);
        File.WriteAllText(descriptor, descriptorText.Replace("\"SampleGame\"", "\"OtherGame\"", StringComparison.Ordinal));
        var undeclared = await Game();
        Require(undeclared.ExitCode != 0 && (undeclared.StdOut + undeclared.StdErr).Contains("has rules but no descriptor declares it", StringComparison.Ordinal),
            "Undeclared rules module was not rejected: " + undeclared.StdErr);
        File.WriteAllText(descriptor, descriptorText.Replace("\"MacOS\"", "\"Android\"", StringComparison.Ordinal)
            .Replace("\"Windows\"", "\"Android\"", StringComparison.Ordinal).Replace("[\"Android\", \"Android\"]", "[\"Android\"]", StringComparison.Ordinal));
        var untargeted = await Game();
        Require(untargeted.ExitCode != 0 && (untargeted.StdOut + untargeted.StdErr).Contains("does not target", StringComparison.Ordinal),
            "Game built for a platform outside targetPlatforms: " + untargeted.StdErr);

        // 프로젝트 engineVersion이 SDK 엔진의 주·부와 다르면(오래된 프로젝트·더 새 프로젝트 모두) 연결하지 않는다.
        string templateEngine = $"\"engineVersion\": \"{engineVersion.Major}.{engineVersion.Minor}\"";
        Require(descriptorText.Contains(templateEngine, StringComparison.Ordinal),
            "Game template engineVersion does not match Build/Build.version: " + descriptorText);
        foreach (string other in new[] { $"{engineVersion.Major}.{engineVersion.Minor + 1}", $"{engineVersion.Major + 1}.{engineVersion.Minor}" })
        {
            File.WriteAllText(descriptor, descriptorText.Replace(templateEngine, $"\"engineVersion\": \"{other}\"", StringComparison.Ordinal));
            var mismatched = await Game();
            string expected = $"SampleGame.rocksproject: engineVersion {other} does not match the installed SDK engine {engineVersion}; " +
                $"set engineVersion to {engineVersion.Major}.{engineVersion.Minor} to upgrade the project.";
            Require(mismatched.ExitCode != 0 && (mismatched.StdOut + mismatched.StdErr).Contains(expected, StringComparison.Ordinal),
                $"Game with engineVersion {other} was not rejected against the SDK engine {engineVersion}: " + mismatched.StdErr);
        }
    }
    finally
    {
        File.WriteAllText(descriptor, descriptorText);
    }

    Require((await Game()).ExitCode == 0, "Build failed after restoring the project descriptor");
    Pass("project-descriptor-validates-modules-platforms-and-engine-version", timer.Elapsed);

    // 프로젝트 플러그인: 꺼진 플러그인과 Editor 모듈은 컴파일하지 않고, 켜면 타깃이 참조하지 않아도 빌드한다.
    timer.Restart();
    var pluginRoot = Path.Combine(game, "Plugins", "Extras");
    try
    {
        Directory.CreateDirectory(Path.Combine(pluginRoot, "Source", "Extras", "Private"));
        Directory.CreateDirectory(Path.Combine(pluginRoot, "Source", "ExtrasEditor", "Private"));
        File.WriteAllText(Path.Combine(pluginRoot, "Extras.rocksplugin"), """
            { "fileVersion": 1, "version": 1, "versionName": "1.0", "friendlyName": "Extras",
              "modules": [ { "name": "Extras", "type": "Runtime" }, { "name": "ExtrasEditor", "type": "Editor" } ] }
            """);
        File.WriteAllText(Path.Combine(pluginRoot, "Source", "Extras", "Extras.Build.cs"), """
            using Rocks.Build;
            using Rocks.Build.Rules;

            public sealed class ExtrasModule : ModuleRules
            {
                public override NativeModuleInput Configure(BuildContext context) => new()
                {
                    Name = "Extras", ModuleDirectory = "Plugins/Extras/Source/Extras", Sources = context.Sources("Plugins/Extras/Source/Extras/Private")
                };
            }

            public sealed class ExtrasEditorModule : ModuleRules
            {
                public override NativeModuleInput Configure(BuildContext context) => new()
                {
                    Name = "ExtrasEditor", ModuleDirectory = "Plugins/Extras/Source/ExtrasEditor", Sources = context.Sources("Plugins/Extras/Source/ExtrasEditor/Private")
                };
            }
            """);
        File.WriteAllText(Path.Combine(pluginRoot, "Source", "Extras", "Private", "Extras.cpp"),
            "int ExtrasValue() noexcept;\nint ExtrasValue() noexcept { return 3; }\n");
        File.WriteAllText(Path.Combine(pluginRoot, "Source", "ExtrasEditor", "Private", "ExtrasEditor.cpp"),
            "#error \"an Editor module must not be compiled for a game target\"\n");

        var disabled = await Game();
        Require(disabled.ExitCode == 0, "Game with a disabled plugin failed: " + disabled.StdErr);
        Require(!ReadActionReport().Actions.Any(action => action.Module is "Extras" or "ExtrasEditor"),
            "A disabled plugin module was built");

        File.WriteAllText(descriptor, descriptorText.Replace("\"targetPlatforms\"",
            "\"plugins\": [ { \"name\": \"Extras\", \"enabled\": true } ],\n  \"targetPlatforms\"", StringComparison.Ordinal));
        var enabled = await Game();
        Require(enabled.ExitCode == 0, "Game with an enabled plugin failed: " + enabled.StdOut + enabled.StdErr);
        var enabledReport = ReadActionReport();
        Require(enabledReport.Actions.Any(action => action.Module == "Extras" && action.Kind == "Archive" && action.Executed),
            "An enabled plugin module was not built");
        Require(!enabledReport.Actions.Any(action => action.Module == "ExtrasEditor"), "An Editor plugin module was built");
    }
    finally
    {
        File.WriteAllText(descriptor, descriptorText);
        Directory.Delete(Path.Combine(game, "Plugins"), true);
    }

    Require((await Game()).ExitCode == 0, "Build failed after removing the project plugin");
    Pass("project-plugins-enable-and-filter-modules", timer.Elapsed);

    // 드라이브 루트(Windows subst): SDK가 드라이브 루트여도 SDK 경로 검사가 통과하고(예전 "SDK path escapes its root"), 게임 프로젝트가
    // 드라이브 루트여도 MSBuild 경유 인자가 깨지지 않는다(예전 "Z:\"의 \"가 따옴표 escape로 읽혀 뒤 인자가 한 인자로 붙었다).
    if (OperatingSystem.IsWindows())
    {
        timer.Restart();
        var driveGame = Path.Combine(fixture, "drive", "SampleGame");
        await NewGame(driveGame);
        var used = DriveInfo.GetDrives().Select(drive => char.ToUpperInvariant(drive.Name[0])).ToHashSet();
        var letters = Enumerable.Range('K', 'Z' - 'K' + 1).Select(value => (char)value).Where(value => !used.Contains(value)).Take(2).ToArray();
        Require(letters.Length == 2, "No free drive letters for the drive-root test");
        string sdkDrive = letters[0] + ":\\";
        string gameDrive = letters[1] + ":\\";
        var mapped = new List<string>();
        try
        {
            foreach ((string drive, string target) in new[] { (sdkDrive, sdk), (gameDrive, driveGame) })
            {
                var created = await ProcessRunner.RunAsync(new("cmd.exe", ["/d", "/c", "subst", drive[..2], target], root));
                Require(created.ExitCode == 0, "subst failed: " + created.StdOut + created.StdErr);
                mapped.Add(drive[..2]);
            }

            var direct = await Cli("game", "--sdk", sdkDrive, "--project", gameDrive, "--configuration", "Debug");
            Require(direct.ExitCode == 0, "Game build with a drive-root SDK and project failed: " + direct.StdOut + direct.StdErr);
            var msbuildGame = await ProcessRunner.RunAsync(new("dotnet", ["msbuild", Path.Combine(root, "Rocks.proj"), "-t:Game", "-p:Configuration=Debug",
                "-p:SdkDirectory=" + sdkDrive, "-p:GameDirectory=" + gameDrive, "-p:Compiler=" + toolchain.CompilerPath, "-nologo", .. msbuildJobs], root,
                Timeout: TimeSpan.FromMinutes(10)));
            File.AppendAllText(Path.Combine(reports, "sdk-integration.log"), "msbuild drive-root game\n" + msbuildGame.StdOut + msbuildGame.StdErr + "\n");
            Require(msbuildGame.ExitCode == 0, "MSBuild game build with drive-root paths failed: " + msbuildGame.StdOut + msbuildGame.StdErr);
            var driveReport = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(GameProjectLayout.DefaultOutput(gameDrive, "SampleGame", NativeConfiguration.Debug), "action-report.json")))!;
            Require(driveReport.Succeeded && driveReport.ExecutedActions == 0,
                $"The MSBuild drive-root game build after the CLI build executed {driveReport.ExecutedActions} actions");
            var driveRun = await ProcessRunner.RunAsync(new(driveReport.ModuleOutputs["SampleGameLaunch"], [], gameDrive, toolchain.Environment));
            Require(driveRun.ExitCode == 0, "Drive-root game failed at runtime");
        }
        finally
        {
            foreach (string drive in mapped)
            {
                await ProcessRunner.RunAsync(new("cmd.exe", ["/d", "/c", "subst", drive, "/D"], root));
            }
        }

        Pass("drive-root-sdk-and-game", timer.Elapsed);
    }

    // 끝 구분자가 붙은 디렉터리 인자: MSBuild NativeOutput은 같은 출력으로 빌드되고(예전에는 증거 preset이 빈 조각을 가져 거부됐다),
    // sdk --destination은 그 디렉터리에 설치된다(예전에는 stage가 destination 안에 생겨 Move가 실패하고 빈 디렉터리가 남았다).
    timer.Restart();
    var trailingOutput = engineReport[..^"action-report.json".Length];
    var trailingBuild = await ProcessRunner.RunAsync(new("dotnet", ["msbuild", Path.Combine(root, "Rocks.proj"), "-t:Build", "-p:RocksTarget=SdkProbe",
        "-p:Configuration=Debug", "-p:Compiler=" + toolchain.CompilerPath, "-p:NativeOutput=" + trailingOutput, "-nologo", .. msbuildJobs], root,
        Timeout: TimeSpan.FromMinutes(20)));
    File.AppendAllText(Path.Combine(reports, "sdk-integration.log"), "msbuild trailing NativeOutput\n" + trailingBuild.StdOut + trailingBuild.StdErr + "\n");
    Require(trailingBuild.ExitCode == 0, "MSBuild with a trailing-separator NativeOutput failed: " + trailingBuild.StdOut + trailingBuild.StdErr);
    var trailingReport = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(engineReport))!;
    Require(trailingReport.Succeeded && trailingReport.ExecutedActions == 0,
        $"A trailing-separator NativeOutput did not reuse the same output ({trailingReport.ExecutedActions} actions)");
    var trailingSdk = Path.Combine(fixture, "installed-trailing");
    // --register on은 게시한 뒤 등록부에 넣는다(Docs/Design/ProjectFiles.ko.md 10.2절).
    var trailingExport = await Cli("sdk", "--root", root, "--target", "SdkProbe", "--configurations", "Debug",
        "--destination", trailingSdk + Path.DirectorySeparatorChar, "--register", "on");
    Require(trailingExport.ExitCode == 0 && File.Exists(Path.Combine(trailingSdk, "rocks-sdk.json")) &&
        !Directory.EnumerateDirectories(trailingSdk, "*.staging-*").Any(),
        "SDK export to a trailing-separator destination failed: " + trailingExport.StdOut + trailingExport.StdErr);
    Require(new JsonSdkRegistry(registryFile).List().Any(entry => string.Equals(Path.GetFullPath(entry.Path), Path.GetFullPath(trailingSdk),
        StringComparison.OrdinalIgnoreCase)), "sdk --register on did not register the SDK");
    // Server 변형이 없는 SDK로 Server 타깃을 빌드하면 다시 내보내는 방법과 함께 멈춘다(Docs/Design/BuildTargets 3.7절 BS7b).
    if (serverVariant)
    {
        var withoutServer = await Cli("game", "--sdk", trailingSdk, "--project", game, "--target", "SampleGameServer", "--configuration", "Debug");
        Require(withoutServer.ExitCode != 0 && withoutServer.StdErr.Contains("has no Server variant for the Debug configuration; export it with " +
            "'sdk --variants Game+Server'", StringComparison.Ordinal), "A Server target without the SDK Server variant was not rejected: " +
            withoutServer.StdOut + withoutServer.StdErr);
    }

    Pass("trailing-separator-directory-arguments", timer.Elapsed);

    // 다중 구성 내보내기의 입력 거부와 실패 원자성(10.3절): sdk는 --configuration을 받지 않고, 구성이 둘 이상이면 --output을 받지 않는다. 앞
    // 구성을 합친 뒤 실패하면(시험 hook) 대상도 stage도 남지 않는다.
    timer.Restart();
    var rejectedSdk = Path.Combine(fixture, "installed-rejected");
    var singleOption = await Tool("sdk", "--root", root, "--target", "SdkProbe", "--configuration", "Debug", "--destination", rejectedSdk);
    Require(singleOption.ExitCode != 0 && singleOption.StdErr.Contains("not --configuration", StringComparison.Ordinal),
        "sdk accepted --configuration: " + singleOption.StdOut + singleOption.StdErr);
    var sharedOutput = await Tool("sdk", "--root", root, "--target", "SdkProbe", "--configurations", "Debug+Release", "--output",
        Path.Combine(root, "out", "sdk-shared-output"), "--destination", rejectedSdk);
    Require(sharedOutput.ExitCode != 0 && sharedOutput.StdErr.Contains("only with a single SDK configuration", StringComparison.Ordinal),
        "sdk accepted --output with two configurations: " + sharedOutput.StdOut + sharedOutput.StdErr);
    var failingEnvironment = new Dictionary<string, string?>(cliEnvironment, cliEnvironment.Comparer)
    {
        ["ROCKS_SDK_EXPORT_TEST"] = "1",
        ["ROCKS_SDK_EXPORT_TEST_FAIL_AFTER"] = "Debug"
    };
    var interrupted = await ProcessRunner.RunAsync(new("dotnet", [cli, "sdk", "--root", root, "--target", "SdkProbe", "--configurations", "Debug+Release",
        "--destination", rejectedSdk, "--compiler", toolchain.CompilerPath, .. cliJobs], root, failingEnvironment, Timeout: TimeSpan.FromMinutes(20)));
    Require(interrupted.ExitCode != 0 && interrupted.StdErr.Contains("Test failure after the Debug SDK configuration", StringComparison.Ordinal) &&
        !Directory.Exists(rejectedSdk) && !Directory.EnumerateDirectories(fixture, "installed-rejected.staging-*").Any(),
        "A failure after the first SDK configuration left an SDK or a stage: " + interrupted.StdOut + interrupted.StdErr);
    Pass("sdk-export-rejections-and-atomicity", timer.Elapsed);

    // Release SDK: 엔진 라이브러리는 ThinLTO bitcode이고, 게임 Release가 같은 LLVM으로 link해 실행된다.
    timer.Restart();
    var releaseSdk = Path.Combine(fixture, "installed-release");
    // 두 구성 SDK(Docs/Design/ProjectFiles.ko.md 10.3절, V10): Debug와 Release를 한 SDK로 조립한다(Debug 엔진은 앞에서 빌드해 0 action이다).
    // 문서의 명령 그대로 pwsh에서 Rocks.proj /t:InstalledSdk와 -p:SdkConfigurations=Debug+Release로 부른다(MSBuild -p:는 쉼표·세미콜론을
    // 속성 구분자로 읽는다). 기본 변형(Windows는 Game+Editor+Server, Editor는 Debug만)을 모두 빌드하므로 다른 단계보다 제한이 길다.
    static string Quoted(string value) => "'" + value.Replace("'", "''", StringComparison.Ordinal) + "'";
    var releaseExport = await ProcessRunner.RunAsync(new("pwsh", ["-NoLogo", "-NoProfile", "-Command",
        $"& dotnet msbuild {Quoted(Path.Combine(root, "Rocks.proj"))} -t:InstalledSdk -p:SdkConfigurations=Debug+Release -p:SdkTarget=SdkProbe " +
        (serverVariant ? "-p:SdkServerTarget=SdkProbeServer " : "") +
        $"{Quoted("-p:SdkDestination=" + releaseSdk)} {Quoted("-p:Compiler=" + toolchain.CompilerPath)} " +
        $"{string.Join(' ', msbuildJobs)} -nologo; exit $LASTEXITCODE"], root, cliEnvironment, Timeout: SdkExportTimeout()));
    File.AppendAllText(Path.Combine(reports, "sdk-integration.log"), "msbuild InstalledSdk Debug+Release\n" + releaseExport.StdOut + releaseExport.StdErr + "\n");
    Require(releaseExport.ExitCode == 0, "Release SDK export through Rocks.proj failed: " + releaseExport.StdOut + releaseExport.StdErr);
    static bool ContainsBitcode(string path)
    {
        byte[] bytes = File.ReadAllBytes(path);
        for (int index = 0; index + 4 <= bytes.Length; ++index)
        {
            if (bytes[index] == 0x42 && bytes[index + 1] == 0x43 && bytes[index + 2] == 0xc0 && bytes[index + 3] == 0xde)
            {
                return true;
            }
        }

        return false;
    }

    using (var releaseManifest = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(releaseSdk, "rocks-sdk.json"))))
    {
        Require(releaseManifest.RootElement.GetProperty("Configurations").EnumerateObject().Select(entry => entry.Name).SequenceEqual(["Debug", "Release"]) &&
            !Directory.Exists(Path.Combine(releaseSdk, "Libraries")) && Directory.Exists(Path.Combine(releaseSdk, "Configurations", "Debug", "Libraries")),
            "The two-configuration SDK does not carry Debug and Release under Configurations/");
    }

    Require(Directory.GetFiles(Path.Combine(releaseSdk, "Configurations", "Release", "Libraries")).All(ContainsBitcode),
        "Release SDK libraries are not ThinLTO bitcode archives");
    var releaseGame = await Cli("game", "--sdk", releaseSdk, "--project", game, "--configuration", "Release");
    Require(releaseGame.ExitCode == 0, "Release game build against the Release SDK failed: " + releaseGame.StdOut + releaseGame.StdErr);
    var releaseReport = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(GameProjectLayout.DefaultOutput(game, "SampleGame", NativeConfiguration.Release), "action-report.json")))!;
    var releaseRun = await ProcessRunner.RunAsync(new(releaseReport.ModuleOutputs["SampleGameLaunch"], [], game, toolchain.Environment));
    Require(releaseRun.ExitCode == 0, "Release ThinLTO game failed at runtime");
    var twoConfigurationDebug = await Cli("game", "--sdk", releaseSdk, "--project", game, "--configuration", "Debug");
    Require(twoConfigurationDebug.ExitCode == 0, "Debug game build against the two-configuration SDK failed: " + twoConfigurationDebug.StdOut +
        twoConfigurationDebug.StdErr);
    var missingConfiguration = await Cli("game", "--sdk", releaseSdk, "--project", game, "--configuration", "Development");
    Require(missingConfiguration.ExitCode != 0 && missingConfiguration.StdErr.Contains("has no Development configuration (it has Debug, Release)", StringComparison.Ordinal),
        "A configuration missing from the two-configuration SDK was not rejected: " + missingConfiguration.StdErr);
    Pass("release-thinlto-sdk-and-game", timer.Elapsed);

    // 등록부로 고를 때 구성도 본다(10.1절): 같은 엔진 패치의 Debug SDK와 Debug·Release SDK를 함께 등록하면 Release 빌드는 Release를 가진 SDK를
    // 모호함 없이 고르고(바로 앞에서 같은 SDK로 빌드했으므로 0 action이다), 둘 다 가진 Debug는 동률 오류다.
    timer.Restart();
    Require((await Tool("sdk-register", "--sdk", sdk)).ExitCode == 0 && (await Tool("sdk-register", "--sdk", releaseSdk)).ExitCode == 0,
        "sdk-register failed");
    var chosen = await Cli("game", "--project", game, "--configuration", "Release");
    var chosenReport = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(GameProjectLayout.DefaultOutput(game, "SampleGame",
        NativeConfiguration.Release), "action-report.json")))!;
    Require(chosen.ExitCode == 0 && chosen.StdOut.Contains("Installed SDK: " + releaseSdk, StringComparison.OrdinalIgnoreCase) && chosenReport.Succeeded &&
        chosenReport.ExecutedActions == 0, "The Release game build without --sdk did not pick the SDK with Release: " + chosen.StdOut + chosen.StdErr);
    var tied = await Cli("game", "--project", game, "--configuration", "Debug");
    Require(tied.ExitCode != 0 && (tied.StdOut + tied.StdErr).Contains("all fit engineVersion", StringComparison.Ordinal),
        "Two registered SDKs with Debug at the same patch must be ambiguous: " + tied.StdOut + tied.StdErr);

    Require((await Tool("sdk-unregister", "--sdk", sdk)).ExitCode == 0 && (await Tool("sdk-unregister", "--sdk", releaseSdk)).ExitCode == 0 &&
        (await Tool("sdk-unregister", "--sdk", trailingSdk)).ExitCode == 0, "sdk-unregister failed");
    Pass("sdk-registry-picks-by-configuration", timer.Elapsed);

    // 게임 모드 프로젝트 파일(Docs/Design/ProjectFiles.ko.md 10.4절): 생성·왕복·평가·NMake 실행·associate 재생성(Windows).
    timer.Restart();
    await GameProjectFilesTests.RunAsync(cli, sdk, game, toolchain.CompilerPath, cliEnvironment);
    Pass("game-project-files", timer.Elapsed);
    success = true;
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine(error);
    Console.Error.WriteLine("Fixture retained: " + fixture);
    cases.Add(new { name = "failure", status = "FAIL", detail = error.Message });
    return 1;
}
finally
{
    AtomicFile.WriteIfChanged(Path.Combine(reports, "sdk-integration-report.json"), JsonSerializer.Serialize(new
    { status = success ? "PASS" : "FAIL", tests = cases, fixture }, new JsonSerializerOptions { WriteIndented = true }));
    if (success && Directory.Exists(fixture))
    {
        foreach (var file in Directory.GetFiles(fixture, "*", SearchOption.AllDirectories))
        {
            SetReadOnly(file, false);
        }

        Directory.Delete(fixture, recursive: true);
    }
}

// SDK 내보내기의 제한이다. 출력이 없으면 엔진 모듈 전체를 처음부터 빌드하므로 다른 명령보다 길다.
static TimeSpan SdkExportTimeout() => TimeSpan.FromMinutes(90);

// 빌드하는 명령(sdk·game)에는 --jobs도 넘긴다. new-project는 빌드하지 않아 그 옵션을 받지 않는다.
Task<ProcessResult> Cli(params string[] arguments) =>
    Tool([.. arguments, "--compiler", toolchain.CompilerPath, .. arguments[0] is "sdk" or "game" ? cliJobs : []]);

// 컴파일러 옵션을 받지 않는 명령(sdk-register 등)도 부른다.
async Task<ProcessResult> Tool(params string[] arguments)
{
    var command = new[] { cli }.Concat(arguments).ToArray();
    var timeout = arguments[0] == "sdk" ? SdkExportTimeout() : TimeSpan.FromMinutes(10);
    var result = await ProcessRunner.RunAsync(new("dotnet", command, root, cliEnvironment, Timeout: timeout));
    File.AppendAllText(Path.Combine(reports, "sdk-integration.log"), string.Join(" ", arguments) + "\n" + result.StdOut + result.StdErr + "\n");
    return result;
}

Task<ProcessResult> Game() => Cli("game", "--sdk", sdk, "--project", game, "--configuration", "Debug");

// 템플릿에서 게임 fixture를 만든다(new-project, 디렉터리 이름이 프로젝트 이름). 프로젝트 파일은 만들지 않는다.
async Task NewGame(string directory)
{
    var created = await Cli("new-project", "--template", Path.Combine(root, "Templates", "Game", "Foundation"), "--name", Path.GetFileName(directory),
        "--destination", Path.GetDirectoryName(directory)!, "--sdk", sdk, "--projectfiles", "off");
    Require(created.ExitCode == 0, "new-project failed: " + created.StdOut + created.StdErr);
}

NativeBuildResult ReadActionReport() => JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(output, "action-report.json")))!;

void Pass(string name, TimeSpan elapsed)
{
    Console.WriteLine("[PASS] " + name);
    cases.Add(new { name, status = "PASS", durationMs = elapsed.TotalMilliseconds });
}

static void Require(bool condition, string message)
{
    if (!condition)
    {
        throw new InvalidOperationException(message);
    }
}

static void SetReadOnly(string path, bool value)
{
    if (OperatingSystem.IsWindows())
    {
        File.SetAttributes(path, value ? File.GetAttributes(path) | FileAttributes.ReadOnly : File.GetAttributes(path) & ~FileAttributes.ReadOnly);
    }
    else
    {
        var mode = File.GetUnixFileMode(path);
        File.SetUnixFileMode(path, value ? mode & ~(UnixFileMode.UserWrite | UnixFileMode.GroupWrite | UnixFileMode.OtherWrite) : mode | UnixFileMode.UserWrite);
    }
}

static void CopyTree(string source, string destination)
{
    Directory.CreateDirectory(destination);
    foreach (var file in Directory.GetFiles(source))
    {
        File.Copy(file, Path.Combine(destination, Path.GetFileName(file)));
    }

    foreach (var directory in Directory.GetDirectories(source))
    {
        CopyTree(directory, Path.Combine(destination, Path.GetFileName(directory)));
    }
}

// 어셈블리의 포함 리소스 이름이다(적재하지 않고 메타데이터만 읽는다).
static HashSet<string> ManifestResources(string assemblyPath)
{
    using var stream = File.OpenRead(assemblyPath);
    using var pe = new System.Reflection.PortableExecutable.PEReader(stream);
    var reader = System.Reflection.Metadata.PEReaderExtensions.GetMetadataReader(pe);
    return reader.ManifestResources.Select(handle => reader.GetString(reader.GetManifestResource(handle).Name)).ToHashSet(StringComparer.Ordinal);
}
