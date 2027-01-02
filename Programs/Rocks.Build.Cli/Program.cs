using System.Text.Json;
using Rocks.Build;
using Rocks.Build.Cli;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

Console.OutputEncoding = new System.Text.UTF8Encoding(false);
Console.InputEncoding = new System.Text.UTF8Encoding(false);
using var cancellation = new CancellationTokenSource();
Console.CancelKeyPress += (_, e) =>
{
    e.Cancel = true;
    cancellation.Cancel();
};

try
{
    // 편집기의 정상 취소 신호(입력 pipe의 끝 — Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 M1)를 떼고 명령을 돈다.
    int exit = await CancelSignal.RunAsync(args, cancellation, BuildCommand.RunAsync);
    // 파일 해시 기억을 다음 빌드에 남긴다(FileHashCache — BuildCommand가 붙였을 때만).
    FileHashCache.SaveAll();
    return exit;
}
catch (OperationCanceledException)
{
    FileHashCache.SaveAll();
    return CancelSignal.ReportCancelled();
}
catch (Exception error)
{
    Console.Error.WriteLine($"ROCKS-BUILD-ERROR: {error.Message}");
    FileHashCache.SaveAll();
    // Visual Studio NMake 빌드(Build/IdeBuild.ps1)에서는 오류 목록에 잡히는 정규 형식 한 줄을 더 낸다(Docs/Design/ProjectFiles.ko.md 7.1절).
    if (Environment.GetEnvironmentVariable("ROCKS_IDE_BUILD") == "1")
    {
        Console.WriteLine($"error RB0001: {error.Message}");
    }

    return 2;
}

namespace Rocks.Build.Cli
{
    public static class BuildCommand
    {
        public static Task<int> RunAsync(string[] args, CancellationToken cancellationToken) => RunAsync(args, cancellationToken, null);

        // profile이 있으면 묶음 크기 실측의 실행 하나를 도는 build다(UnityProfileCommand가 부른다 — Docs/Design/UnityBuildPch.ko.md 12절).
        // 조합이 있으면 그 모듈에만 조합을 재정의로 얹고, 빌드 대상을 그 모듈로 줄이고, 그 모듈의 object를 지워 처음부터 컴파일한 뒤 결과
        // 행을 채운다. 조합이 없으면(준비 실행) 그 모듈이 의존하는 모듈만 빌드한다. 출력은 이 명령의 것이어야 한다(평소 빌드 출력 거부).
        // sdkAssembly가 있으면 다중 구성 SDK 내보내기(SdkExportCommand)가 부른 구성 하나의 sdk 빌드다. 빌드가 끝나면 그 구성을 조립에 더한다.
        // prerequisites가 false면 선행 타깃을 빌드하지 않는다(Docs/Design/BuildTargets 3.11절 — 주 빌드가 평탄한 목록으로 이미 빌드한
        // 선행 타깃의 안쪽 빌드다).
        // knownToolchain은 같은 옵션으로 이미 찾은 툴체인이다(선행 타깃 빌드가 주 빌드의 것을 받는다 — 툴체인 탐색의 프로세스 탐침·VS 환경 준비를 한 빌드에서
        // 두 번 하지 않는다, Docs/Design/ReflectionHeaderParser.ko.md HP7c).
        // sdkVariant가 Editor·Server면 SDK 내보내기가 부른 그 변형 타깃의 build다(Docs/Design/RocksStrata 30.4절 1, Docs/Design/BuildTargets 3.7절
        // BS7b). 빌드가 끝나면 그 구성의 변형으로 조립에 더한다.
        // snapshots가 있으면 선행 타깃 빌드다. 소스와 HEAD가 바로 앞 빌드와 같으면 그 git 상태를 쓴다(Docs/Design/BuildReuse 9.12절).
        internal static async Task<int> RunAsync(string[] args, CancellationToken cancellationToken, UnityProfileRun? profile,
            SdkAssembly? sdkAssembly = null, bool prerequisites = true, NativeToolchain? knownToolchain = null, SdkVariant? sdkVariant = null,
            EvidenceSnapshotChain? snapshots = null)
        {
            if (sdkVariant is not null && (sdkVariant == SdkVariant.Game || sdkAssembly is null || args.Length == 0 || args[0] != "build"))
            {
                throw new ArgumentException("An SDK Editor or Server variant build is a build that an SDK export assembles.");
            }

            if (args.Length == 0)
            {
                throw new ArgumentException("Expected build, test, sdk, game, sparks, bootstrap, clean, clear-compile-store, sdk-register, sdk-unregister, associate, " +
                    "new-project, shell-register, shell-unregister, unity-profile, run-tests, or projectfiles command.");
            }

            if (args[0] == UnityProfileCommand.Name)
            {
                return await UnityProfileCommand.RunAsync(args.Skip(1).ToArray(), cancellationToken);
            }

            if (args[0] == ProjectFilesCommand.Name)
            {
                return await ProjectFilesCommand.RunAsync(args.Skip(1).ToArray(), cancellationToken);
            }

            if (profile is not null && args[0] != "build")
            {
                throw new ArgumentException("A unity profile run is a build.");
            }

            var options = Parse(args.Skip(1).ToArray());
            var allowed = args[0] switch
            {
                "game" => new HashSet<string>(["sdk", "project", "target", "configuration", "output", "compiler", "jobs", SingleFileCommand.Option, MetadataLayout.VerifySourcesOption, RequireVerifiedToolchainOption, .. BuildModeOptions], StringComparer.Ordinal),
                // 게임 프로젝트의 Sparks 단계만 돈다(편집기 저장 경로 — Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절).
                SparksCommand.Name => SparksCommand.Options,
                // 설치 SDK 내보내기는 데스크톱만이다: platform·android-*·ios-*·adb가 표에 없어 파싱이 거부한다.
                "sdk" => new HashSet<string>(["root", "target", "configuration", "configurations", "output", "compiler", "rules", "jobs", "destination", "register", SdkExportCommand.VariantsOption, SdkExportCommand.EditorTargetOption, SdkExportCommand.ServerTargetOption, MetadataLayout.VerifySourcesOption, PublicHeaderChecks.Option, RequireVerifiedToolchainOption, .. BuildModeOptions], StringComparer.Ordinal),
                "build" or "test" => new HashSet<string>([.. args[0] == "test" ? new[] { TestJobsOption } : [], "root", "target", "configuration", "output", "compiler", "rules", "jobs", "platform", SingleFileCommand.Option, "android-abi", "android-api", "android-ndk", "adb", .. IosOptions, MetadataLayout.VerifySourcesOption, PlanOnlyOption, PublicHeaderChecks.Option, RequireVerifiedToolchainOption, .. BuildModeOptions], StringComparer.Ordinal),
                // 미리 빌드한 바이너리를 사용자 저장소에 받는다(build·test는 받지 않는다, Docs/Design/ShaderSystem 8절 2항).
                "bootstrap" => new HashSet<string>(["root", "library", "store", "mirror", "offline", "check", "windows-sdk"], StringComparer.Ordinal),
                // bootstrap한 도구 파일의 BLAKE3를 manifest에 기록한다(Docs/Design/ContentHash.ko.md 4.1.3절).
                ThirdPartyRecordBlake3Command.Name => new HashSet<string>(["root", "library", "store"], StringComparer.Ordinal),
                // 작업 사본들이 함께 쓰는 컴파일 결과 저장소를 비운다(Docs/Design/BuildReuse 3.6.3절).
                ClearCompileStoreCommand.Name => new HashSet<string>(["root"], StringComparer.Ordinal),
                // 출력 디렉터리 하나를 비운다(Docs/Design/ProjectFiles.ko.md 7.3절 — Visual Studio Clean·Rebuild가 부른다).
                CleanCommand.Name => new HashSet<string>(["root", "project", "target", "configuration", "platform", "android-abi", "ios-sdk", "output"], StringComparer.Ordinal),
                // 설치 SDK 등록부와 게임 프로젝트 연결(Docs/Design/ProjectFiles.ko.md 10.1·10.2절).
                SdkCommands.Register => new HashSet<string>(["sdk"], StringComparer.Ordinal),
                SdkCommands.Unregister => new HashSet<string>(["sdk", "id"], StringComparer.Ordinal),
                SdkCommands.Associate => new HashSet<string>(["project", "sdk", "id", "version"], StringComparer.Ordinal),
                // .rocksproject 탐색기 메뉴(Docs/Design/ProjectFiles.ko.md 12절).
                "shell-register" or "shell-unregister" => new HashSet<string>(StringComparer.Ordinal),
                // 템플릿에서 새 게임 프로젝트를 만든다(Docs/Design/ProjectFiles.ko.md 11.5절).
                NewProjectCommand.Name => new HashSet<string>(["template", "name", "destination", "sdk", "projectfiles", "compiler"], StringComparer.Ordinal),
                // 지어 둔 시험 실행 파일을 여러 프로세스로 나눠 돌린다(Docs/Design/BuildTargets 3.16절).
                RunTestsCommand.Name => new HashSet<string>(["root", "jobs", .. RunTestsCommand.Options], StringComparer.Ordinal),
                _ => throw new ArgumentException($"Unknown command: {args[0]}")
            };
            foreach (var name in options.Keys)
            {
                if (!allowed.Contains(name))
                {
                    throw new ArgumentException($"Option --{name} is not supported by '{args[0]}'.");
                }
            }

            // game의 --sdk는 선택이다(없으면 .rocksproject의 SDK 연결로 고른다, Docs/Design/ProjectFiles.ko.md 10.1절).
            foreach (var name in args[0] is "game" or SparksCommand.Name ? new[] { "project" } : args[0] == "sdk" ? new[] { "destination" } : Array.Empty<string>())
            {
                if (!options.TryGetValue(name, out var value) || string.IsNullOrWhiteSpace(value))
                {
                    throw new ArgumentException($"Command '{args[0]}' requires --{name} <path>.");
                }
            }

            if (args[0] == "game")
            {
                return await InstalledSdk.BuildGameAsync(options, cancellationToken);
            }

            if (args[0] == SparksCommand.Name)
            {
                return await SparksCommand.RunAsync(options, cancellationToken);
            }

            if (args[0] is SdkCommands.Register or SdkCommands.Unregister or SdkCommands.Associate)
            {
                int registered = SdkCommands.Run(args[0], options, SdkRegistries.Default());
                // 연결을 바꾸면 이미 만든 게임 프로젝트 파일을 다시 만든다(Docs/Design/ProjectFiles.ko.md 10.4절, Windows 호스트).
                return registered != 0 || args[0] != SdkCommands.Associate || !OperatingSystem.IsWindows()
                    ? registered
                    : await GameProjectFiles.RegenerateAsync(options["project"], cancellationToken);
            }

            if (args[0] is "shell-register" or "shell-unregister")
            {
                return OperatingSystem.IsWindows() ? ShellRegistration.Run(args[0], SdkRegistries.Default())
                    : throw new ArgumentException($"'{args[0]}' registers the Windows Explorer menu and runs on Windows hosts only.");
            }

            if (args[0] == NewProjectCommand.Name)
            {
                return await NewProjectCommand.RunAsync(options, cancellationToken);
            }

            if (args[0] == RunTestsCommand.Name)
            {
                return await RunTestsCommand.RunAsync(options, cancellationToken);
            }

            if (args[0] == CleanCommand.Name)
            {
                return await CleanCommand.RunAsync(options, cancellationToken);
            }

            if (args[0] == "bootstrap")
            {
                return await ThirdPartyBootstrapCommand.RunAsync(options, cancellationToken);
            }

            if (args[0] == ThirdPartyRecordBlake3Command.Name)
            {
                return ThirdPartyRecordBlake3Command.Run(options);
            }

            if (args[0] == ClearCompileStoreCommand.Name)
            {
                return ClearCompileStoreCommand.Run(options);
            }

            if (args[0] is not ("build" or "test" or "sdk"))
            {
                throw new ArgumentException($"Unknown command: {args[0]}");
            }

            // 설치 SDK는 구성마다 이 빌드 흐름을 돌려 한 SDK로 조립한다(Docs/Design/ProjectFiles.ko.md 10.3절).
            if (args[0] == "sdk" && sdkAssembly is null)
            {
                return await SdkExportCommand.RunAsync(args, options, cancellationToken);
            }

            // 받은 경로는 디스크에 있는 철자로 맞춘다(Docs/Design/UnityBuildPch.ko.md 4.4절). 규칙 평가와 메타 생성이 빌드 엔진보다 먼저
            // 이 경로로 파일을 쓰므로 여기서 한다.
            var root = PathSpelling.OnDisk(Path.GetFullPath(options.GetValueOrDefault("root", Directory.GetCurrentDirectory())));
            var configuration = Configuration(options);
            // 값이 틀린 빌드 방식 옵션은 출력을 만들기 전에 거부한다.
            _ = CompileStoreSettings.FromEnvironment(root, options.GetValueOrDefault(CompileStoreOption));
            foreach (string mode in BuildModeOptions.Where(mode => mode is not (TimingOption or CompileStoreOption)))
            {
                Switch(options, mode);
            }

            Timing(options);
            bool headerChecks = Switch(options, PublicHeaderChecks.Option);
            // 파일 하나 컴파일(Docs/Design/ProjectFiles.ko.md 7.4절)은 build 전용이고 계획만·묶음 실측과 함께 쓰지 않는다. 출력을 만지기 전에 알린다.
            bool singleFile = options.ContainsKey(SingleFileCommand.Option);
            if (singleFile && (args[0] != "build" || profile is not null || options.GetValueOrDefault(PlanOnlyOption, "off") == "on"))
            {
                throw new ArgumentException($"--{SingleFileCommand.Option} compiles single files with 'build' only, without --{PlanOnlyOption} on.");
            }

            var targetName = options.GetValueOrDefault("target", args[0] == "sdk" ? "Engine" : "Foundation");
            // --platform android면 NDK로 교차 빌드한다(--android-abi arm64|x86_64, --android-api, --android-ndk). --platform ios면 Xcode iOS
            // SDK로 교차 빌드한다(--ios-sdk simulator|device, 기본 simulator — Docs/Design/IosPlatform.ko.md 3.1절).
            var platform = options.GetValueOrDefault("platform", "host");
            if (platform is not ("host" or "android" or "ios"))
            {
                throw new ArgumentException("platform must be host, android or ios.");
            }

            bool android = platform == "android";
            bool ios = platform == "ios";
            if (!android && options.Keys.Any(key => key.StartsWith("android-", StringComparison.Ordinal) || key == "adb"))
            {
                throw new ArgumentException("--android-* and --adb options require --platform android.");
            }

            if (!ios && options.Keys.Any(key => key.StartsWith("ios-", StringComparison.Ordinal)))
            {
                throw new ArgumentException("--ios-* options require --platform ios.");
            }

            if (android && options.ContainsKey("compiler"))
            {
                throw new ArgumentException("--compiler is not used for --platform android; pass --android-ndk instead.");
            }

            var phases = new BuildPhases();
            string androidAbi = options.GetValueOrDefault("android-abi", "arm64");
            int androidApi = int.TryParse(options.GetValueOrDefault("android-api", "26"), out var api) ? api
                : throw new ArgumentException("android-api must be an integer.");
            string iosSdk = options.GetValueOrDefault("ios-sdk", "simulator");
            if (iosSdk is not ("simulator" or "device"))
            {
                throw new ArgumentException("ios-sdk must be simulator or device.");
            }

            bool iosSimulator = iosSdk == "simulator";
            bool iosRun = options.GetValueOrDefault("ios-run", "off") switch
            {
                "on" => true,
                "off" => false,
                _ => throw new ArgumentException("ios-run must be on or off.")
            };
            if (iosRun && (args[0] != "build" || !iosSimulator))
            {
                throw new ArgumentException("--ios-run on runs a simulator app bundle after 'build' with --ios-sdk simulator only (device launch: " +
                    "xcrun devicectl device process launch).");
            }

            string platformName = android ? "android-" + androidAbi : ios ? (iosSimulator ? "ios-simulator" : "ios")
                : OperatingSystem.IsWindows() ? "windows" : "macos";
            // 끝 구분자를 뗀다(out\custom\이면 아래 증거 preset이 빈 조각을 가져 거부됐다).
            var output = PathSpelling.OnDisk(Path.TrimEndingDirectorySeparator(Path.GetFullPath(options.GetValueOrDefault("output",
                EnginePlanning.DefaultOutput(root, platformName, targetName, configuration)))));
            // build·test·sdk의 증거는 <root>/out/<preset>에 쓰므로 출력은 그 아래여야 한다. 출력·잠금을 만들기 전에 알린다.
            if (!DirectoryPath.IsStrictlyUnder(output, Path.Combine(root, "out")))
            {
                throw new ArgumentException($"--output must be under {Path.Combine(root, "out")} (build evidence location): {output}");
            }

            // 실측 실행은 그 모듈의 object를 지우고 보고서·증분 기록을 덮어쓴다. 출력을 만지기 전에 이 명령의 출력인지 다시 확인한다.
            if (profile is not null)
            {
                UnityProfile.RequireClaimedOutput(output);
            }

            // 엔진 버전의 단일 출처(Build/Build.version)를 이 실행에서 한 번만 읽는다(Docs/Design/ReflectionFoundations.ko.md 8.2절).
            // 값은 NativeBuildRequest.EngineVersion(BuildInfo 생성 TU)과 SDK manifest로만 가고 action key·ContextFingerprint에는 넣지
            // 않는다 — 넣으면 버전을 올릴 때마다 모든 compile key가 바뀐다.
            var engineVersion = EngineVersion.Read(EngineVersion.PathIn(root));

            var toolchain = knownToolchain ?? (android
                ? await NativeToolchains.DiscoverAndroidAsync(androidAbi, androidApi, options.GetValueOrDefault("android-ndk"), cancellationToken)
                : ios ? await NativeToolchains.DiscoverIosAsync(iosSimulator, options.GetValueOrDefault("compiler"), cancellationToken, phases)
                : await NativeToolchains.DiscoverAsync(options.GetValueOrDefault("compiler"), cancellationToken, phases));
            if (NativeToolchains.EnvironmentNotice(toolchain) is string notice)
            {
                Console.WriteLine(notice);
            }

            phases.Mark("prepare.toolchain.other");
            // 옵션 값은 출력을 만들기 전에 확인하고, 미검증 실패는 아래 evidence를 시작한 뒤 FAIL로 남긴다(6.2절).
            bool requireVerified = ToolchainCheck.RequireVerified(options.GetValueOrDefault(ToolchainCheck.RequireVerifiedOption));
            if (!requireVerified && ToolchainCheck.Notice(toolchain) is string unverified)
            {
                Console.WriteLine(unverified);
            }

            var context = new BuildContext(root, output, toolchain.Platform, toolchain.Architecture, configuration);
            var rulesPath = options.GetValueOrDefault("rules", HostTool(root, "Rocks.Engine.Rules"));
            HostTools.Require(rulesPath);
            var ruleSet = RuleLoader.LoadAll(rulesPath, context);
            var rules = RuleLoader.Select(ruleSet, targetName, context.Platform);
            // 모르는 모듈 이름은 출력과 잠금을 만들기 전에 알린다(메타 생성까지 가지 않는다).
            if (profile is not null && !rules.Modules.Any(module => string.Equals(module.Name, profile.Module, StringComparison.OrdinalIgnoreCase)))
            {
                throw new ArgumentException($"Unknown module {profile.Module}: no module rule has that name.");
            }

            // 설치 SDK의 엔진 라이브러리는 구성 기본 로그 하한으로 빌드되어야 한다. 게임은 같은 기본값으로 컴파일되므로 다르면 ODR 위반이다.
            if (args[0] == "sdk" && rules.Target.LinkType != NativeLinkType.Monolithic)
            {
                throw new ArgumentException($"Target {targetName}: an installed SDK is exported from a Monolithic build only (Modular SDK export is " +
                    "not supported yet — BuildTargets BS8d).");
            }

            // 시험 동반 타깃(Docs/Design/BuildTargets 3.8절 BS8d6)은 출력·잠금을 만들기 전에 확인한다. 하니스 전에 빌드한다.
            IReadOnlyList<(string Target, string Executable)> testPrograms = args[0] == "test"
                ? TestPrograms(rules, name => RuleLoader.Load(rulesPath, name, context).Target)
                : [];

            // 설치 SDK는 Game 매크로 조합만 싣는다(Docs/Design/BuildTargets 3.2절 BD5·BS2a).
            if (args[0] == "sdk" && !rules.Target.Kind.Defines.SequenceEqual(new TargetKind(TargetType.Game).Defines))
            {
                throw new ArgumentException($"Target {targetName}: an installed SDK is exported from the Game macro combination only (this is a " +
                    $"{rules.Target.Type} target or a Program with CompileWithEditor or WithEditorData).");
            }

            if (args[0] == "sdk" && rules.Target.LogCompiledMinimum is not null)
            {
                throw new ArgumentException($"Target {targetName}: LogCompiledMinimum cannot be overridden for an installed SDK export " +
                    "(game builds compile against the SDK with the configuration default).");
            }

            // SDK Editor 변형은 Modular·Editor 매크로 조합·구성 기본 로그 하한 타깃이다(Docs/Design/RocksStrata 30.4절 1 — 게임 Editor 타깃이 이
            // 엔진 모듈 공유 라이브러리를 그대로 쓴다).
            if (sdkVariant == SdkVariant.Editor && (rules.Target.LinkType != NativeLinkType.Modular ||
                !rules.Target.Kind.Defines.SequenceEqual(new TargetKind(TargetType.Editor).Defines) || rules.Target.LogCompiledMinimum is not null))
            {
                throw new ArgumentException($"Target {targetName}: the SDK Editor variant is exported from a Modular Editor target with the " +
                    "configuration default LogCompiledMinimum.");
            }

            // SDK Server 변형은 Monolithic·클라이언트 코드 없음·구성 기본 로그 하한 타깃이고, 게임이 정적으로 링크하므로 옆에 실을 선행 타깃 파일이 없다
            // (Docs/Design/BuildTargets 3.7절 BS7b).
            if (sdkVariant == SdkVariant.Server && (rules.Target.Type != TargetType.Server || rules.Target.LinkType != NativeLinkType.Monolithic ||
                rules.Target.LogCompiledMinimum is not null || rules.Target.PrerequisiteTargets.Count != 0))
            {
                throw new ArgumentException($"Target {targetName}: the SDK Server variant is exported from a Monolithic Server target with the " +
                    "configuration default LogCompiledMinimum and no prerequisite targets.");
            }

            // 선행 타깃(Docs/Design/BuildTargets 3.11절)은 build·test가 주 타깃의 메타 생성 전에 따로 빌드한다. 계획만·파일 하나 컴파일·묶음
            // 실측은 주 타깃의 일부만 다루므로 빌드하지 않는다. 설치 SDK export는 선행 타깃을 싣지 않는다(Editor 변형은 보통 build라 싣는다).
            if (args[0] == "sdk" && rules.Target.PrerequisiteTargets.Count != 0)
            {
                throw new ArgumentException($"Target {targetName}: an installed SDK export does not build prerequisite targets " +
                    "(Docs/Design/BuildTargets section 3.11).");
            }

            IReadOnlyList<TargetRules> prerequisiteTargets = prerequisites && args[0] is ("build" or "test") && !singleFile && profile is null &&
                options.GetValueOrDefault(PlanOnlyOption, "off") != "on"
                ? RuleLoader.PrerequisitesOf(rules.Target, ruleSet.Targets, toolchain.Platform, configuration)
                : [];

            phases.Mark("prepare.rules");
            Directory.CreateDirectory(output);
            await using var invocationLock = await OutputInvocationLock.AcquireAsync(output, cancellationToken);
            phases.Mark("prepare.output-lock");
            // 앞 실행의 PASS 보고서가 이번 실행의 실패(메타 단계·빌드 예외 포함)를 성공으로 보이게 하지 않는다.
            // 파일 하나 컴파일은 빌드 보고서(action-report)를 바꾸지 않는다.
            if (!singleFile)
            {
                WritePendingReport(output, "Current build has not completed.");
            }

            Directory.CreateDirectory(Path.Combine(output, "Generated"));
            // 파일 해시를 빌드 사이에 기억한다(Docs/Design/ReflectionHeaderParser.ko.md HP7c — 툴체인·입력 파일 재해시). 작업 사본의 out 하나를 모든 대상이 함께 쓴다.
            FileHashCache.BuildInputs.Attach(Path.Combine(root, "out", ".rocks-file-hashes.json"));
            FileHashCache.HeaderMarks.Attach(Path.Combine(root, "out", ".rocks-header-marks.json"));
            FileHashCache.SourceMarks.Attach(Path.Combine(root, "out", ".rocks-source-marks.json"));
            phases.Mark("prepare.file-hashes");
            var evidence = await BuildEvidence.StartAsync(root, Path.GetRelativePath(Path.Combine(root, "out"), output), toolchain.Environment,
                phases: phases, chain: snapshots);
            // 나란히 도는 다른 빌드가 방금 읽은 소스를 다시 읽지 않게 바로 저장한다(Docs/Design/UnityBuildPch.ko.md 4.8절).
            FileHashCache.SourceSnapshots.Share();
            phases.Mark("prepare.source-snapshot.share");
            phases.RecordTo(evidence);
            evidence.Phases = phases;
            evidence.SetConfiguration(configuration.ToString(), targetName, configuration == NativeConfiguration.Asan ? "address" : "none", toolchain.CompilerPath, toolchain.Identity);
            evidence.SetToolchainVerified(toolchain.ToolchainVerified, toolchain.StlClangCheck);
            if (ToolchainCheck.Enforce(toolchain, requireVerified) is string rejected)
            {
                await Console.Error.WriteLineAsync(rejected);
                await evidence.FinishAsync(rejected);
                return 1;
            }

            try
            {
                // 모듈 소유 메타데이터의 배치(생성 include 디렉터리·명세 경로·검증)를 타깃에서 도달하는 모듈에 대해 정한다.
                // 아래 모든 단계가 이 결과를 쓰고, 검증 실패도 build-evidence에 기록된다.
                // 엔진 플러그인(Docs/Design/BuildTargets 3.9절): 타깃이 켠 플러그인의 모듈만 기술자 종류대로 남기고(끈 플러그인 모듈과
                // 그 사용은 오류), 주 실행 파일에 링크하도록 표시한다. 켠 플러그인 모듈은 타깃이 참조하지 않아도 빌드 대상이다.
                // 규칙 해석·플러그인 적용·메타 배치는 projectfiles와 같은 함수다(Docs/Design/ProjectFiles.ko.md 8.1절).
                EngineLayout layout = EnginePlanning.Layout(rules, context, root, toolchain, configuration, createDirectories: true);
                phases.Mark("prepare.layout");
                phases.RecordTo(evidence);
                if (rules.Target.ScriptPolicies.ReleaseNotice(targetName, rules.Target.Kind, configuration) is { } scriptNotice)
                {
                    Console.WriteLine(scriptNotice);
                }

                var pluginSet = layout.PluginSet;
                if (args[0] == "sdk" || sdkVariant is not null)
                {
                    // 몇 시간 걸리는 빌드 전에 알린다.
                    InstalledSdk.Contents(rules.Target, pluginSet, rules.Modules, layout.Metadata.Modules, layout.BuildRoots);
                }

                // 선행 타깃을 자기 규칙으로, 같은 옵션(구성·도구 체인·플랫폼·빌드 방식)으로 따로 빌드한다(3.11절). 목록은 이미 평탄하므로 안쪽
                // 빌드는 선행 타깃을 다시 펼치지 않는다. 출력은 그 타깃의 기본 출력이고 --output이면 형제 디렉터리다.
                // 선행 빌드는 바로 이어서 돈다. 소스가 그대로면 git status를 시작에 다시 부르지 않는다. 첫 빌드는 이 빌드의 시작, 그다음은 앞 빌드의 끝의 것을 쓴다.
                var prerequisiteSnapshots = new EvidenceSnapshotChain { Latest = evidence.AtStart };
                foreach (TargetRules prerequisite in prerequisiteTargets)
                {
                    string[] prerequisiteArguments = ["build", .. options.Where(pair => pair.Key is not ("target" or "output" or TestJobsOption))
                        .SelectMany(pair => new[] { "--" + pair.Key, pair.Value }), "--target", prerequisite.Name,
                        .. options.ContainsKey("output")
                            ? new[] { "--output", SeparateTargetOutput(output, root, platformName, prerequisite.Name, configuration) }
                            : []];
                    Console.WriteLine($"Prerequisite target {prerequisite.Name}: building before {targetName}.");
                    var prerequisiteStart = System.Diagnostics.Stopwatch.GetTimestamp();
                    // 선행 빌드는 주 빌드와 같은 컴파일러·플랫폼 옵션이라 같은 툴체인이다(다시 찾지 않는다).
                    int prerequisiteExit = await RunAsync(prerequisiteArguments, cancellationToken, null, null, prerequisites: false, knownToolchain: toolchain,
                        snapshots: prerequisiteSnapshots);
                    evidence.RecordStep("prerequisite", prerequisiteArguments, prerequisiteExit,
                        System.Diagnostics.Stopwatch.GetElapsedTime(prerequisiteStart));
                    if (prerequisiteExit != 0)
                    {
                        await evidence.FinishAsync($"Prerequisite target {prerequisite.Name} failed to build.");
                        return 1;
                    }
                }

                // 선행 타깃 빌드의 시간은 prerequisite 단계에 있다.
                phases.Skip();
                string[] buildRoots = layout.BuildRoots;
                var plan = layout.Metadata;
                FileHashCache.BuildInputs.Refresh();
                // 메타 단계 세션: 입력 메모(native와 함께 쓴다)·판정 기록·보고(Docs/Design/BuildReuse 2장).
                MetadataSession metaSession = MetadataSession.Create(context, toolchain,
                    CompileStoreSettings.FromEnvironment(root, options.GetValueOrDefault(CompileStoreOption)));
                var metaStart = System.Diagnostics.Stopwatch.GetTimestamp();
                var metadata = await MetadataRunner.GenerateAsync(context, toolchain, plan, rules.Target,
                    HostTool(root, "Rocks.MetaCompiler"), cancellationToken, buildRoots, jobs: Jobs(options), verifySources: VerifyMetadataSources(options),
                    session: metaSession, verification: args[0] == "test", phases: phases);
                phases.Mark("metadata.cleanup");
                phases.RecordTo(evidence);
                TimeSpan metaElapsed = System.Diagnostics.Stopwatch.GetElapsedTime(metaStart);
                evidence.RecordStep("metadata", ["Rocks.MetaCompiler", targetName], metadata, metaElapsed);
                if (metadata != 0)
                {
                    metaSession.Finish(succeeded: false);
                    await evidence.FinishAsync("Metadata validation failed.");
                    return 1;
                }

                // 셰이더 파라미터 구조체 생성(Docs/Design/ShaderSystem 16.2절 SSD49)은 리플렉션 게시 뒤다(헤더가 리플렉션 생성 헤더를 include할 수 있다).
                var shaderStart = System.Diagnostics.Stopwatch.GetTimestamp();
                int shaderParameters = await ShaderParameterRunner.GenerateAsync(context, toolchain, plan, rules.Target, HostTool(root, "Rocks.MetaCompiler"),
                    cancellationToken, session: metaSession);
                TimeSpan shaderElapsed = System.Diagnostics.Stopwatch.GetElapsedTime(shaderStart);
                evidence.RecordStep("shader-parameters", ["Rocks.MetaCompiler", "shader-parameters", targetName], shaderParameters, shaderElapsed);
                phases.Skip();
                metaSession.Finish(shaderParameters == 0, new Dictionary<string, long>
                {
                    ["metadata"] = (long)metaElapsed.TotalMilliseconds,
                    ["shader-parameters"] = (long)shaderElapsed.TotalMilliseconds
                });
                // 입력이 그대로인지 다시 보고 증분 기록과 보고를 쓴다.
                phases.Mark("metadata.records");
                phases.RecordTo(evidence);
                if (shaderParameters != 0)
                {
                    await evidence.FinishAsync("Shader parameter generation failed.");
                    return 1;
                }

                FileHashCache.BuildInputs.Share();
                phases.Mark("metadata.file-hashes");
                // 파일 하나 컴파일: 메타 생성까지 평소처럼 한 뒤 고른 소스의 논리 명령만 돈다(증분 기록·보고서·평소 object는 그대로다).
                if (options.TryGetValue(SingleFileCommand.Option, out string? files))
                {
                    int compiled = await SingleFileCommand.RunAsync(EnginePlanning.Request(toolchain, configuration, rules.Target, root, output,
                        plan.Modules, buildRoots, engineVersion, Jobs(options)), files, root, cancellationToken,
                        SingleFileCommand.EngineTargets(root, rulesPath, targetName, toolchain, configuration, engineVersion));
                    await evidence.FinishAsync("Single-file compile: no build was run.");
                    return compiled;
                }

                var modules = plan.Modules.ToList();
                var targets = buildRoots.ToList();
                // native 단계의 증거에 남길 공개 헤더 검사 여부다. 검사가 없는 타깃이면 비어 있다.
                string[] headerCheckArguments = [];
                if (profile is not null)
                {
                    int index = modules.FindIndex(module => string.Equals(module.Name, profile.Module, StringComparison.OrdinalIgnoreCase));
                    if (index < 0)
                    {
                        throw new ArgumentException($"Module {profile.Module} is not built by target {targetName}.");
                    }

                    // 규칙의 정식 이름이다(명령줄 철자의 대소문자와 다를 수 있다). 보고서 이름과 행 계산이 이 이름을 쓴다.
                    string profiled = modules[index].Name;
                    profile.ResolvedModule = profiled;
                    // 평소 빌드의 증거와 구별되게 실측 실행임을 남긴다.
                    evidence.RecordStep(UnityProfileCommand.Name, [UnityProfileCommand.Name, profiled, profile.Case?.Name ?? "prepare"], 0, TimeSpan.Zero);
                    if (profile.Case is null)
                    {
                        // 준비 실행: 그 모듈이 의존하는 모듈만 빌드한다(그 모듈 자신은 조합마다 한 번씩만 컴파일한다).
                        targets = modules[index].AllDependencies.Concat(modules[index].DynamicModules).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
                        if (targets.Count == 0)
                        {
                            var prepared = await evidence.FinishAsync();
                            return prepared.Status == "PASS" ? 0 : 1;
                        }
                    }
                    else
                    {
                        modules[index] = UnityProfile.Apply(modules[index], profile.Case);
                        targets = [profiled];
                        // 조합마다 처음부터 컴파일하게 그 모듈의 object·묶음 파일과 PCH를 지운다(의존 모듈의 object는 cache hit으로 남는다).
                        foreach (string directory in UnityProfile.ModuleOutputDirectories(output, profiled))
                        {
                            if (Directory.Exists(directory))
                            {
                                Directory.Delete(directory, recursive: true);
                            }
                        }
                    }
                }
                else if (rules.Target.CheckPublicHeaders)
                {
                    // 공개 헤더 검사 모듈은 정적 라이브러리라 Modular에서는 공유 라이브러리가 된다(Docs/Design/BuildTargets 3.5절 BS1a).
                    if (rules.Target.LinkType != NativeLinkType.Monolithic)
                    {
                        throw new ArgumentException($"Target {rules.Target.Name}: CheckPublicHeaders needs a Monolithic target.");
                    }

                    // 모듈마다 자기 공개 환경만으로 공개 헤더를 컴파일한다(BD9 — BS1a). --header-checks off면 만들지 않고 그 사실을 남긴다(BS1d).
                    headerCheckArguments = ["--" + PublicHeaderChecks.Option, headerChecks ? "on" : "off"];
                    if (headerChecks)
                    {
                        targets.AddRange(PublicHeaderChecks.Add(modules, targets, output, toolchain));
                    }
                }

                // --plan-only on(build 전용): 메타 생성과 계획까지만 하고 compile_commands.json·묶음 파일을 쓴 뒤 끝낸다. 아무것도
                // 컴파일하지 않았으므로 증거는 PASS가 아니다.
                bool planOnly = options.GetValueOrDefault(PlanOnlyOption, "off") switch
                {
                    "on" when args[0] == "build" => true,
                    "off" => false,
                    "on" => throw new ArgumentException($"--{PlanOnlyOption} on is supported by 'build' only."),
                    _ => throw new ArgumentException($"{PlanOnlyOption} must be on or off.")
                };
                FileHashCache.BuildInputs.Refresh();
                phases.Mark("prepare.header-checks");
                phases.RecordTo(evidence);
                var nativeStart = System.Diagnostics.Stopwatch.GetTimestamp();
                var result = await new NativeBuildEngine().BuildAsync(EnginePlanning.Request(toolchain, configuration, rules.Target, root, output,
                    modules, targets, engineVersion, Jobs(options)) with
                {
                    Unity = Switch(options, UnityOption),
                    Pch = Switch(options, PchOption),
                    Adaptive = Switch(options, AdaptiveOption),
                    Timing = Timing(options),
                    TimingLabel = targetName,
                    PlanOnly = planOnly,
                    WorkingCopyStatus = evidence.GitStatusAtStart,
                    MeasureProcesses = profile?.Case is not null,
                    InputMemo = metaSession.Memo,
                    CompileStore = CompileStoreSettings.FromEnvironment(root, options.GetValueOrDefault(CompileStoreOption))
                }, cancellationToken);
                // 벽시계는 native 단계가 끝난 바로 이 자리에서 잡는다(뒤의 출력·보고서 쓰기를 넣지 않는다).
                TimeSpan nativeElapsed = System.Diagnostics.Stopwatch.GetElapsedTime(nativeStart);
                string? headerCheckNotice = headerCheckArguments.Length != 0 && !headerChecks ? PublicHeaderChecks.SkippedNotice(targetName) : null;
                if (result.PlanOnly)
                {
                    if (headerCheckNotice is not null)
                    {
                        Console.WriteLine(headerCheckNotice);
                    }

                    foreach (string planNotice in result.Notices)
                    {
                        Console.WriteLine("note: " + planNotice);
                    }

                    RecordNativePhases(evidence, targetName, result.Phases, nativeElapsed);

                    Console.WriteLine($"Plan only: wrote {result.CompilationDatabasePath} and {result.UnityBatches} unity batch file(s); no action was run.");
                    if (!result.Succeeded)
                    {
                        Console.Error.WriteLine("Plan only: FAIL; the build would stop before compiling.\n" + result.Failure);
                    }

                    await evidence.FinishAsync(result.Failure ?? "Plan only: no action was run.");
                    return result.Succeeded ? 0 : 1;
                }

                Print(result);
                if (headerCheckNotice is not null)
                {
                    Console.WriteLine(headerCheckNotice);
                }

                // Visual Studio 프로젝트 파일 낡음 경고(Docs/Design/ProjectFiles.ko.md 9절). 생성기 모델과 같은 조건(Windows 호스트, PCH 켬,
                // 기본 출력, IDE 구성)일 때만 비교한다 — Android·--pch off 빌드의 논리 명령은 IDE 모델과 다르고, --output·Coverage 빌드는
                // 프로젝트 파일이 가리키는 출력이 아니다.
                if (!android && OperatingSystem.IsWindows() && Switch(options, PchOption) && !options.ContainsKey("output") &&
                    ProjectFilesCommand.IsIdeConfiguration(configuration) &&
                    ProjectFilesStaleness.Warning(root, rules.Target, configuration, toolchain, result) is string stale)
                {
                    Console.WriteLine(stale);
                }

                AtomicFile.WriteIfChanged(Path.Combine(output, "action-report.json"), JsonSerializer.Serialize(result, JsonOptions));
                evidence.RecordStep("native", ["Rocks.Build", targetName, configuration.ToString(), .. headerCheckArguments], result.Succeeded ? 0 : 1, nativeElapsed);
                RecordNativePhases(evidence, targetName, result.Phases, nativeElapsed);

                if (!result.Succeeded)
                {
                    if (profile is not null)
                    {
                        NativeActionResult? failed = result.Actions.FirstOrDefault(action => action.Executed && !action.Succeeded);
                        profile.Failure = UnityProfile.FirstErrorLine(failed is null ? result.Failure : failed.StdErr + "\n" + failed.StdOut + "\n" + result.Failure);
                    }

                    await evidence.FinishAsync(result.Failure);
                    return 1;
                }

                if (profile?.Case is not null)
                {
                    profile.Row = UnityProfile.Row(profile.Case, result, targets[0], nativeElapsed);
                }

                if (args[0] == "sdk")
                {
                    await sdkAssembly!.AddConfigurationAsync(root, configuration, toolchain, engineVersion, evidence.SourceBefore,
                        InstalledSdk.Contents(rules.Target, pluginSet, rules.Modules, plan.Modules, targets), plan.Generated, result, cancellationToken);
                }

                // Editor 변형: 선행 타깃 출력의 bin 파일(ShaderCompileWorker — 엔진 코드가 실행 파일 옆에서 찾는다)을 실행 파일 옆에 함께 싣는다.
                if (sdkVariant == SdkVariant.Editor)
                {
                    string[] companions = [.. prerequisiteTargets.SelectMany(prerequisite =>
                    {
                        string binaries = Path.Combine(SeparateTargetOutput(options.ContainsKey("output") ? output : null, root, platformName,
                            prerequisite.Name, configuration), "bin");
                        return Directory.Exists(binaries)
                            ? Directory.GetFiles(binaries).Order(StringComparer.Ordinal)
                            : throw new InvalidOperationException($"Prerequisite target {prerequisite.Name} has no bin folder at {binaries}.");
                    })];
                    await sdkAssembly!.AddEditorVariantAsync(root, configuration, toolchain, engineVersion, evidence.SourceBefore, targetName, output,
                        companions, InstalledSdk.Contents(rules.Target, pluginSet, rules.Modules, plan.Modules, targets), plan.Generated, result, cancellationToken);
                }

                if (sdkVariant == SdkVariant.Server)
                {
                    sdkAssembly!.AddServerVariant(root, configuration, toolchain, engineVersion, evidence.SourceBefore, targetName,
                        InstalledSdk.Contents(rules.Target, pluginSet, rules.Modules, plan.Modules, targets), plan.Generated, result);
                }

                string? notices = args[0] is "build" or "test" && profile is null
                    ? InstalledSdk.PublishNotices(rules.Target.Type, output, plan.Modules, targets,
                        linked => ThirdPartyNotices.FromRepository(root, linked))
                    : null;

                // Android APK 프로그램(AndroidPackage)은 링크한 lib<이름>.so를 APK로 묶는다(Docs/Design/AndroidPlatform.ko.md 7절).
                if (android)
                {
                    foreach (NativeModuleInput apkModule in modules.Where(module => module.AndroidPackage is not null &&
                                 result.ModuleOutputs.ContainsKey(module.Name)))
                    {
                        string[] javaDirectories = [.. InstalledSdk.Reachable(plan.Modules, [apkModule.Name])
                            .Select(module => module.AndroidJavaDirectory).OfType<string>()];
                        string apk = await AndroidPackager.PackageAsync(apkModule, result.ModuleOutputs[apkModule.Name], javaDirectories, output,
                            Path.Combine(root, "Engine", "Content", "Localization"), androidAbi, androidApi, configuration, notices, cancellationToken);
                        Console.WriteLine($"Android package: {apk}");
                    }
                }

                // iOS 앱 번들 프로그램(IosPackage)은 링크한 실행 파일을 <이름>.app으로 묶고 서명한다(Docs/Design/IosPlatform.ko.md 9절).
                // --ios-run on이면 시뮬레이터에 설치하고 띄운다(--ios-run-args는 앱 인자, 공백으로 나눈다).
                if (ios)
                {
                    foreach (NativeModuleInput appModule in modules.Where(module => module.IosPackage is not null &&
                                 result.ModuleOutputs.ContainsKey(module.Name)))
                    {
                        string bundle = await IosPackager.PackageAsync(root, appModule, result.ModuleOutputs[appModule.Name], toolchain, configuration,
                            engineVersion, notices, cancellationToken);
                        Console.WriteLine($"iOS app bundle: {bundle}");
                        if (iosRun)
                        {
                            string[] appArguments = options.GetValueOrDefault("ios-run-args", "")
                                .Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                            int appExit = await IosSimulator.InstallAndLaunchAsync(root, bundle, appModule.IosPackage!.BundleIdentifier,
                                options.GetValueOrDefault("ios-device"), appArguments, toolchain.Environment, cancellationToken);
                            Console.WriteLine($"iOS app {appModule.Name} exited with {appExit}.");
                            if (appExit != 0)
                            {
                                await evidence.FinishAsync($"iOS app {appModule.Name} exited with {appExit}.");
                                return 1;
                            }
                        }
                    }
                }

                if (args[0] == "test")
                {
                    if (rules.Target.TestExecutable is null)
                    {
                        throw new ArgumentException("This target has no test executable.");
                    }

                    var report = Path.Combine(output, "foundation-report.json");
                    evidence.BeginTests(report);
                    var executable = result.ModuleOutputs[rules.Target.TestExecutable];
                    if (android || ios)
                    {
                        // 기기·에뮬레이터·시뮬레이터에서 native 테스트를 실행하고 보고서를 받는다. host에서 자식
                        // 프로세스를 띄우는 harness(Fatal 음성 대조 등)와 self·meta 검사는 모바일에서 아직
                        // 실행하지 않는다. iOS는 시뮬레이터만 시험한다(기기 시험은 IP9 — Docs/Design/IosPlatform.ko.md).
                        if (ios && !toolchain.Simulator)
                        {
                            throw new ArgumentException("iOS tests run on the simulator only (--ios-sdk simulator).");
                        }

                        string mobileName = android ? "Android" : "iOS";
                        var deviceStart = System.Diagnostics.Stopwatch.GetTimestamp();
                        int deviceExit = android
                            ? await AndroidDevice.RunTestsAsync(root, executable, report, options.GetValueOrDefault("adb"),
                                toolchain.Environment, cancellationToken)
                            : await IosSimulator.RunTestsAsync(root, executable, report, options.GetValueOrDefault("ios-device"),
                                toolchain.Environment, cancellationToken);
                        evidence.RecordStep(android ? "foundation-android" : "foundation-ios-simulator",
                            [executable, "--seed", "7351", "--json", report], deviceExit,
                            System.Diagnostics.Stopwatch.GetElapsedTime(deviceStart), tests: true);
                        Console.WriteLine($"{mobileName}: device tests and host object checks only; host harness, self, and meta checks were not run.");
                        if (deviceExit != 0)
                        {
                            await evidence.FinishAsync($"{mobileName} device tests failed.");
                            return 1;
                        }

                        // 오브젝트 검사(결정적 수학의 외부 심볼·금지 명령)는 host에서 오브젝트만 읽으므로 모바일에서도 돈다.
                        var objectsCommand = new[] { HostTool(root, "Rocks.ToolTests"), "objects", "--root", root,
                            "--compile-commands", result.CompilationDatabasePath, "--json", Path.Combine(output, "tool-objects-report.json") };
                        var objectsStart = System.Diagnostics.Stopwatch.GetTimestamp();
                        var objects = await ProcessRunner.RunAsync(new("dotnet", objectsCommand, root, toolchain.Environment,
                            TimeLimit: CheckTimeLimit("objects"), Purpose: "running the objects checks"), cancellationToken);
                        Console.Write(objects.StdOut);
                        Console.Error.Write(objects.StdErr);
                        evidence.RecordStep("objects", objectsCommand, objects.ExitCode, System.Diagnostics.Stopwatch.GetElapsedTime(objectsStart),
                            tests: true);
                        if (objects.ExitCode != 0)
                        {
                            await evidence.FinishAsync("objects checks failed.");
                            return 1;
                        }

                        var mobileCompleted = await evidence.FinishAsync();
                        return mobileCompleted.Status == "PASS" ? 0 : 1;
                    }

                    var testStart = System.Diagnostics.Stopwatch.GetTimestamp();
                    // 시험이 많은 타깃은 여러 프로세스로 나눠 돌린다(Docs/Design/BuildTargets 3.16절). 멈춤은 시험 하나의 결과를 기다린 시간으로
                    // 재고, 전체 제한은 CI 작업이 끊기기 전에 보고서를 남기는 장치다.
                    NativeTestRun nativeRun = new(executable, root, Path.Combine(output, "tests"), report)
                    {
                        Environment = toolchain.Environment,
                        Jobs = RunTestsCommand.Jobs(options, TestJobsOption),
                        DefaultJobs = Jobs(options),
                        TotalLimit = NativeTestLimit
                    };
                    NativeTestSummary native = await NativeTestRunner.RunAsync(nativeRun, cancellationToken);
                    evidence.RecordStep("foundation", [executable, "--seed", "7351", "--json", report], native.Succeeded ? 0 : 1,
                        System.Diagnostics.Stopwatch.GetElapsedTime(testStart), tests: true);
                    if (!native.Succeeded)
                    {
                        await evidence.FinishAsync("Foundation tests failed.");
                        return 1;
                    }

                    // 모듈 API 매크로(Docs/Design/BuildTargets 3.8절 BD27)는 빌드가 정의 헤더로 넣는다. 정의 헤더 없이 헤더를 컴파일하는
                    // 검사(native 컴파일 시험·생성 헤더 검증)는 Monolithic 값(빈 값)을 받는다. 그 검사는 타깃 폐포 밖 모듈의 헤더도 경로로 include하므로
                    // (예: Foundation의 meta 시험이 RenderBase 헤더를 쓴다) 저장소의 모든 모듈 규칙에서 만든다(BS8e).
                    // 타깃 매크로 넷(BS2a)도 정의 헤더 없이 Core 헤더를 컴파일하는 native 검사가 받는다. meta 검사는 받지 않는다(메타 컴파일러가 두 조합을
                    // 스스로 정한다 — BS2c).
                    string[] targetMacros = [.. rules.Target.Kind.Defines.SelectMany(define => new[] { "--clang-arg", "-D" + define })];
                    string[] apiMacros = [.. rules.Modules.Where(module => !module.ThirdParty)
                        .SelectMany(module => new[] { "--clang-arg", "-D" + LinkTypes.ApiMacro(module.Name) + "=" })];
                    var checks = new List<string[]> {
                        new[] { "self", "--root", root, "--json", Path.Combine(output, "tool-self-report.json") },
                        // native 검사의 컴파일 시험(AlgorithmsCompilerTests 등)도 Core 헤더를 include하므로 구성·대상 OS 매크로를 받는다.
                        (string[])["native", "--root", root, "--native-executable", executable, "--compiler", toolchain.CompilerPath, "--compile-commands", result.CompilationDatabasePath,
                            "--clang-arg", "-D" + NativeConfigurations.BuildMacro(configuration), "--clang-arg", "-D" + NativeConfigurations.PlatformMacro(toolchain.Platform),
                            "--clang-arg", "-D" + LinkTypes.MonolithicDefine(rules.Target.LinkType), .. targetMacros, .. apiMacros,
                            "--json", Path.Combine(output, "tool-native-report.json")]
                    };
                    if (configuration == NativeConfiguration.Asan)
                    {
                        checks[1] = [.. checks[1], "--asan"];
                    }

                    // Modular 시험 타깃(Docs/Design/BuildTargets 3.8절 BS8d5·BS8d6)은 native 시험 실행 파일과 native 하니스(크래시·Launch)를
                    // 돈다. host self·meta 검사는 링크 방식과 무관한 도구 검사라 Monolithic 시험 타깃이 돈다. 하니스는 호스트 공유 라이브러리
                    // (크래시 probe 함수가 그 안에 있다 — cdb 모듈 이름)를 받는다.
                    bool modular = rules.Target.LinkType == NativeLinkType.Modular;
                    if (modular)
                    {
                        Console.WriteLine("Modular: native tests and native harness; host self and meta checks run with the Monolithic test target.");
                        checks.RemoveAt(0);
                        // 공유 라이브러리 이름은 모듈 규칙의 철자를 쓴다(타깃이 적은 이름은 대소문자가 다를 수 있다).
                        NativeModuleInput hostModule = rules.Modules.First(module =>
                            string.Equals(module.Name, rules.Target.TestExecutable, StringComparison.OrdinalIgnoreCase));
                        checks[0] = [.. checks[0], "--host-module", Path.Combine(LinkTypes.SharedLibraryDirectory(output, hostModule, toolchain.Platform),
                            LinkTypes.SharedLibraryFileName(rules.Target.Name, hostModule.Name, toolchain.Platform, configuration))];
                    }

                    // 하니스는 이 타깃이 만드는 프로그램의 시험만 등록한다(Docs/Design/BuildTargets 3.8절 BS8d7). 만드는데 파일이 없으면 시험이 실패한다.
                    int harness = checks.FindIndex(check => check[0] == "native");
                    checks[harness] = [.. checks[harness], .. TargetProgramArguments(rules, result.ModuleOutputs)];

                    // 시험 동반 타깃을 같은 구성·도구 체인·빌드 방식으로 빌드하고 그 실행 파일(동반 빌드 보고서의 모듈 출력)을 하니스에 넘긴다.
                    foreach ((string program, string programExecutable) in testPrograms)
                    {
                        string programOutput = SeparateTargetOutput(options.ContainsKey("output") ? output : null, root, platformName, program, configuration);
                        string[] programArguments = ["build", .. options.Where(pair => pair.Key is not ("target" or "output" or TestJobsOption))
                            .SelectMany(pair => new[] { "--" + pair.Key, pair.Value }), "--target", program, "--output", programOutput];
                        var programStart = System.Diagnostics.Stopwatch.GetTimestamp();
                        int programExit = await RunAsync(programArguments, cancellationToken);
                        evidence.RecordStep("test-program", programArguments, programExit, System.Diagnostics.Stopwatch.GetElapsedTime(programStart));
                        if (programExit != 0)
                        {
                            await evidence.FinishAsync($"Test program target {program} failed to build.");
                            return 1;
                        }

                        var programReport = JsonSerializer.Deserialize<NativeBuildResult>(File.ReadAllText(Path.Combine(programOutput, "action-report.json")),
                            JsonOptions)!;
                        string programPath = programReport.ModuleOutputs[programExecutable];
                        int nativeCheck = checks.FindIndex(check => check[0] == "native");
                        checks[nativeCheck] = [.. checks[nativeCheck], "--program", programExecutable + "=" + programPath];
                    }

                    if (plan.Generated.Count != 0 && !modular)
                    {
                        // 생성 헤더 검증 컴파일은 Core 헤더를 include하므로 이 구성·대상 OS의 매크로가 필요하다.
                        checks.Add(["meta", "--root", root, "--compiler", toolchain.CompilerPath, "--metacompiler", HostTool(root, "Rocks.MetaCompiler"),
                            "--clang-arg", "-D" + NativeConfigurations.BuildMacro(configuration),
                            "--clang-arg", "-D" + NativeConfigurations.PlatformMacro(toolchain.Platform),
                            "--clang-arg", "-D" + LinkTypes.MonolithicDefine(rules.Target.LinkType), .. apiMacros,
                            "--json", Path.Combine(output, "tool-meta-report.json")]);
                    }

                    foreach (var check in checks)
                    {
                        var command = new[] { HostTool(root, "Rocks.ToolTests") }.Concat(check).ToArray();
                        var checkStart = System.Diagnostics.Stopwatch.GetTimestamp();
                        // 제한은 멈춘 검사를 끊는 장치다(CheckTimeLimit). meta는 시험마다 MetaCompiler·Clang을 띄우고 실행 하나가 AST JSON을 두 벌
                        // (에디터·게임 조합) 읽어 CPU를 25초 가까이 쓴다. 3–4코어 CI 러너에서 약 100분 걸리므로 다른 검사보다
                        // 넉넉히 둔다(탐침 하나의 멈춤은 MetaTests.ProbeTimeLimit이 끊는다).
                        ProcessTimeLimit? checkLimit = check[0] == "meta" ? null : CheckTimeLimit(check[0]);
                        var tested = await ProcessRunner.RunAsync(new("dotnet", command, root, toolchain.Environment, Timeout: MetaCheckLimit,
                            OnOutputLine: Console.WriteLine, OnErrorLine: Console.Error.WriteLine, TimeLimit: checkLimit, Purpose: $"running the {check[0]} checks"), cancellationToken);
                        evidence.RecordStep(check[0], command, tested.ExitCode, System.Diagnostics.Stopwatch.GetElapsedTime(checkStart), tests: true);
                        if (tested.ExitCode != 0)
                        {
                            await evidence.FinishAsync($"{check[0]} checks failed.");
                            return 1;
                        }
                    }
                }

                var completed = await evidence.FinishAsync();
                return completed.Status == "PASS" ? 0 : 1;
            }
            catch (Exception error)
            {
                await evidence.FinishAsync(error.Message);
                throw;
            }
        }

        internal static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

        // meta 검사의 고정 제한이다. 이 안에 끝나지 않으면 일하는 중이어도 끊는다.
        private static readonly TimeSpan MetaCheckLimit = TimeSpan.FromMinutes(150);

        // 시험 뒤의 도구 검사(self, native, objects) 하나의 시간 제한이다(Docs/Design/UnityBuildPch.ko.md 13.1절). 바쁜 PC에서 늦은 검사는 끊지 않는다.
        private static ProcessTimeLimit CheckTimeLimit(string check) =>
            new(TimeSpan.FromMinutes(10), Idle: TimeSpan.FromMinutes(10), Maximum: TimeSpan.FromMinutes(60),
                Extended: cpu => Console.WriteLine(string.Create(System.Globalization.CultureInfo.InvariantCulture,
                    $"Tests: the {check} checks passed 10 minutes but are still working ({cpu.TotalSeconds:0} s of CPU time); they may run up to 60 minutes.")));

        // 빌드를 시작하기 전에 실패 상태의 action-report.json을 쓴다. 빌드가 끝나야 실제 결과로 바뀐다.
        internal static void WritePendingReport(string output, string failure) =>
            AtomicFile.WriteIfChanged(Path.Combine(output, "action-report.json"), JsonSerializer.Serialize(new NativeBuildResult
            {
                Succeeded = false,
                ExecutedActions = 0,
                SkippedActions = 0,
                Actions = [],
                ModuleOutputs = new Dictionary<string, string>(),
                CompilationDatabasePath = "",
                Failure = failure
            }, JsonOptions));

        internal static string HostTool(string root, string name) => HostTools.PathOf(root, name);

        internal static NativeConfiguration Configuration(Dictionary<string, string> options) =>
            Enum.TryParse<NativeConfiguration>(options.GetValueOrDefault("configuration", "Debug"), true, out var value) && Enum.IsDefined(value)
                ? value : throw new ArgumentException("Configuration must be Debug, Development, Release, or Asan.");

        internal static int Jobs(Dictionary<string, string> options) =>
            int.TryParse(options.GetValueOrDefault("jobs", Math.Min(8, Environment.ProcessorCount).ToString()), out var value) &&
            value > 0 && value <= ProcessRunner.MaximumConcurrentProcesses
                ? value : throw new ArgumentException($"jobs must be between 1 and {ProcessRunner.MaximumConcurrentProcesses}.");

        // 네이티브 시험 전체의 제한이다. CI 작업의 제한(6시간)보다 짧아 멈춰도 보고서가 남는다.
        private static readonly TimeSpan NativeTestLimit = TimeSpan.FromMinutes(150);

        // 네이티브 시험을 함께 돌리는 프로세스 수다(Docs/Design/BuildTargets 3.16절). 없으면 시험 수, CPU, 메모리로 정한다.
        private const string TestJobsOption = "test-jobs";

        // 빌드 방식 옵션이다(Docs/Design/UnityBuildPch.ko.md 11절). 값은 on|off이고 기본은 모두 on이다. --unity off와 --pch off는 유니티
        // 묶기와 PCH를 끈 검증 변형이고(object는 변형마다 다른 디렉터리 obj/<모듈>/<변형>에 둔다), --adaptive off는 작업 파일 분리를
        // 끈다(CI). 도구 빌드 ID와 compile_commands.json에는 반영되지 않는다.
        internal const string PlanOnlyOption = "plan-only";

        // --timing on|off(기본 off): compile·PCH action에 -ftime-trace를 붙이고 <out>/Timing/<타깃>.timing.json으로 집계한다
        // (Docs/Design/UnityBuildPch.ko.md 12절 — 공유 PCH 헤더 구성을 정하는 자료다).
        internal const string TimingOption = "timing";

        internal static bool Timing(Dictionary<string, string> options) =>
            options.GetValueOrDefault(TimingOption, "off") switch
            {
                "on" => true,
                "off" => false,
                _ => throw new ArgumentException($"{TimingOption} must be on or off.")
            };

        internal const string UnityOption = "unity";

        internal const string PchOption = "pch";

        internal const string AdaptiveOption = "adaptive";

        // --compile-store on|read|verify|off: 다른 작업 사본이 같은 입력으로 만든 컴파일 결과를 함께 쓴다(Docs/Design/BuildReuse 3장). 없으면 환경
        // 변수 ROCKS_COMPILE_STORE를 따른다.
        internal const string CompileStoreOption = "compile-store";

        internal static readonly string[] BuildModeOptions = [UnityOption, PchOption, AdaptiveOption, TimingOption, CompileStoreOption];

        // iOS 교차 빌드 옵션이다(Docs/Design/IosPlatform.ko.md 3.1절·9절): SDK 변형, 시뮬레이터 기기, 빌드 뒤 시뮬레이터 실행과 그 앱 인자.
        internal static readonly string[] IosOptions = ["ios-sdk", "ios-device", "ios-run", "ios-run-args"];

        internal static bool Switch(Dictionary<string, string> options, string name) =>
            options.GetValueOrDefault(name, "on") switch
            {
                "on" => true,
                "off" => false,
                _ => throw new ArgumentException($"{name} must be on or off.")
            };

        // --verify-metadata-sources on|off(기본 off): on이면 MetaCompiler가 게시 전에 생성 소스도 컴파일한다. 본문 계약 위반을 빌드의
        // compile action 대신 메타 단계가 원본 위치와 함께 알린다(Docs/Design/ReflectionGeneratedSources.ko.md 7절).
        internal static bool VerifyMetadataSources(Dictionary<string, string> options) =>
            options.GetValueOrDefault(MetadataLayout.VerifySourcesOption, "off") switch
            {
                "on" => true,
                "off" => false,
                _ => throw new ArgumentException($"{MetadataLayout.VerifySourcesOption} must be on or off.")
            };

        // --require-verified-toolchain on|off(기본 off): on이면 검증 목록(Build/Toolchain.json) 밖의 컴파일러로 빌드하지 않는다(CI — Docs/Design/
        // ClangVersionSupport.ko.md 6.2절). off면 한 줄 알리고 진행한다(build-evidence에 toolchainVerified: false). 판정은 ToolchainCheck가 한다.
        internal const string RequireVerifiedToolchainOption = ToolchainCheck.RequireVerifiedOption;

        internal static Dictionary<string, string> Parse(string[] args)
        {
            var allowed = new HashSet<string>(["root", "target", "configuration", "output", "compiler", "rules", "jobs", "destination", "sdk", "project", "platform", "android-abi", "android-api", "android-ndk", "adb", .. IosOptions, "library", "store", "mirror", "offline", "check", MetadataLayout.VerifySourcesOption, PlanOnlyOption, PublicHeaderChecks.Option, .. BuildModeOptions, "windows-sdk", RequireVerifiedToolchainOption, .. UnityProfileCommand.Options, .. ProjectFilesCommand.Options, .. SdkCommands.Options, .. SdkExportCommand.Options, .. NewProjectCommand.Options, .. SparksCommand.Options, SingleFileCommand.Option, TestJobsOption, .. RunTestsCommand.Options], StringComparer.Ordinal);
            var values = new Dictionary<string, string>(StringComparer.Ordinal);
            for (var index = 0; index < args.Length; index += 2)
            {
                if (!args[index].StartsWith("--", StringComparison.Ordinal) || index + 1 == args.Length ||
                    !allowed.Contains(args[index][2..]) || !values.TryAdd(args[index][2..], args[index + 1]))
                {
                    throw new ArgumentException($"Unknown, duplicate, or incomplete option: {args[index]}");
                }
            }

            return values;
        }

        // 시험 동반 타깃(Docs/Design/BuildTargets 3.8절 BS8d6)의 (타깃, 실행 파일 모듈)이다. 동반 타깃은 Program이고 실행 파일 모듈 하나만
        // 고르며 시험 실행 파일·동반 타깃이 없어야 한다(재귀를 막는다). 이름은 대소문자까지 구별하고 중복은 오류다.
        internal static IReadOnlyList<(string Target, string Executable)> TestPrograms(LoadedRules rules, Func<string, TargetRules> load)
        {
            var programs = new List<(string, string)>();
            var seen = new HashSet<string>(StringComparer.Ordinal);
            foreach (string name in rules.Target.TestPrograms)
            {
                if (!seen.Add(name))
                {
                    throw new ArgumentException($"Target {rules.Target.Name}: test program target {name} is listed more than once.");
                }

                TargetRules program = load(name);
                NativeModuleInput[] executables = [.. program.Modules.Select(module => rules.Modules.FirstOrDefault(value =>
                    string.Equals(value.Name, module, StringComparison.OrdinalIgnoreCase))).OfType<NativeModuleInput>()
                    .Where(module => module.Kind == NativeModuleKind.Executable)];
                if (program.Type != TargetType.Program || program.TestExecutable is not null || program.TestPrograms.Count != 0 ||
                    program.Modules.Count != 1 || executables.Length != 1)
                {
                    throw new ArgumentException($"Target {rules.Target.Name}: test program target {name} must be a Program target with one executable " +
                        "module and no test executable or test programs of its own.");
                }

                programs.Add((program.Name, executables[0].Name));
            }

            return programs;
        }

        // 하니스(Rocks.ToolTests native)에 넘기는, 이 타깃이 시험 실행 파일 말고 만드는 실행 파일 목록이다(Docs/Design/BuildTargets 3.8절
        // BS8d7). 타깃이 모듈 목록에 직접 적은 실행 파일만 센다. 시험 동반 타깃의 프로그램은 빌드한 뒤 --program으로 더한다.
        internal static IReadOnlyList<string> TargetProgramArguments(LoadedRules rules, IReadOnlyDictionary<string, string> moduleOutputs)
        {
            var arguments = new List<string> { "--target-programs" };
            foreach (string name in rules.Target.Modules)
            {
                NativeModuleInput? module = rules.Modules.FirstOrDefault(value => string.Equals(value.Name, name, StringComparison.OrdinalIgnoreCase));
                if (module is { Kind: NativeModuleKind.Executable } &&
                    !string.Equals(module.Name, rules.Target.TestExecutable, StringComparison.OrdinalIgnoreCase))
                {
                    arguments.AddRange(["--program", module.Name + "=" + moduleOutputs[module.Name]]);
                }
            }

            return arguments;
        }

        // 따로 빌드하는 타깃(시험 동반 타깃 BS8d6·선행 타깃 3.11절)의 출력 디렉터리다. 기본은 그 타깃의 기본 출력이고, 주 명령에 --output을
        // 주면 그 경로 뒤에 "-<타깃 소문자>"를 붙인 형제 디렉터리다(주 타깃 출력과 겹치지 않고 같은 out 아래에 있다 — CI가 /p:NativeOutput으로
        // 출력을 정한다).
        internal static string SeparateTargetOutput(string? customOutput, string root, string platformName, string program, NativeConfiguration configuration) =>
            customOutput is null ? EnginePlanning.DefaultOutput(root, platformName, program, configuration)
                : customOutput + "-" + program.ToLowerInvariant();

        // 도구의 진단 없이 실패한 action(시간 초과, 출력 게시 실패 등 — 종료 코드 -1)을 Visual Studio 오류 목록에 잡히는 한 줄로 만든다
        // (Docs/Design/ProjectFiles.ko.md 7.1절). 도구가 종료 코드로 실패했으면 도구의 진단이 이미 잡히므로 null이다.
        internal static string? IdeErrorLine(NativeActionResult action)
        {
            if (action.Succeeded || action.ExitCode != -1)
            {
                return null;
            }

            string? message = action.StdErr.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).FirstOrDefault();
            return $"error RB0001: {message ?? $"{action.Kind} action for {action.OutputPath} failed."}";
        }

        // 네이티브 단계의 구간을 증거에 적는다. 엔진이 이름을 붙이지 않은 나머지(요청 만들기, 잠금 풀기)는 native.other다.
        private static void RecordNativePhases(BuildEvidence evidence, string targetName, IReadOnlyList<NativeBuildPhase> phases, TimeSpan elapsed)
        {
            TimeSpan other = elapsed - phases.Aggregate(TimeSpan.Zero, (sum, phase) => sum + phase.Duration);
            foreach (NativeBuildPhase phase in phases.Append(new("other", other < TimeSpan.Zero ? TimeSpan.Zero : other)))
            {
                evidence.RecordStep("native." + phase.Name, ["Rocks.Build", targetName, phase.Name], 0, phase.Duration);
            }
        }

        internal static void Print(NativeBuildResult result)
        {
            // 받은 액션은 컴파일러가 남긴 글이 있을 때만 알린다(컴파일했을 때와 같은 경고가 보이게).
            foreach (var action in result.Actions.Where(action => action.Executed || (action.Restored && (action.StdOut.Length != 0 || action.StdErr.Length != 0))))
            {
                Console.WriteLine($"[{action.Kind}] {action.Module}: {action.Id}{(action.Restored ? " (restored)" : "")}");
                Console.Write(action.StdOut);
                Console.Error.Write(action.StdErr);
                if (Environment.GetEnvironmentVariable("ROCKS_IDE_BUILD") == "1" && IdeErrorLine(action) is string line)
                {
                    Console.WriteLine(line);
                }
            }

            // 첫 #include 앞의 #define 때문에 묶음에서 뺀 파일을 알린다(Docs/Design/UnityBuildPch.ko.md 6.1절 — 단독 번역 단위로 컴파일한다).
            if (result.UnityDefineExcluded.Count != 0)
            {
                Console.WriteLine($"Unity: {result.UnityDefineExcluded.Count} source file(s) define macros before their first #include and compile as standalone translation units:");
                foreach (string source in result.UnityDefineExcluded)
                {
                    Console.WriteLine("  " + source);
                }
            }

            foreach (string notice in result.Notices)
            {
                Console.WriteLine("note: " + notice);
            }

            Console.WriteLine($"Native build: {(result.Succeeded ? "PASS" : "FAIL")}; executed={result.ExecutedActions}; cached={result.SkippedActions - result.RestoredActions}; restored={result.RestoredActions}; " +
                $"unity-batches={result.UnityBatches}; pch={result.PchActions}; adaptive-separated={result.AdaptiveSeparated}");
            if (result.Failure is not null)
            {
                Console.Error.WriteLine(result.Failure);
            }
        }
    }
}
