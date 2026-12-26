#include "StrataCommand.h"
#include "StrataLog.h"
#include "StrataSettings.h"

#include <Base/Compiler.h>
#include <Core/App/ProcessCommandLine.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <EditorShellApi/EditorShell.h>
#include <HostConfig/HostSettings.h>
#include <Launch/EntryPoint.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ProjectManifestPluginCheck.h>
#include <Platform/Atomics.h>
#include <PlatformWindow/Window.h>
#include <Progress/ProgressCounter.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressTypes.h>
#include <SplashScreen/SplashScreen.h>
#include <SplashScreen/StartupModuleLoads.h>
#include <SplashScreen/StartupProgress.h>
#include <TextCatalog/HostTextService.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>

namespace {

constexpr rocks::StringView SelfTestArgument = "--self-test";
constexpr rocks::StringView SnapshotArgument = "--snapshot";
// 홈 창 self-test 인자다(Docs/Design/RocksStrata 43.4.1절 8 — --self-test와 함께만, 셸이 확인한다).
constexpr rocks::StringView HomeTestArgument = "--home-test";
constexpr rocks::StringView FrameStatsArgument = "--frame-stats";
constexpr rocks::StringView NoSplashArgument = "--no-splash";
// 그래픽 API 검증 계층과 GPU 기반 검증이다(Docs/Design/RocksStrata 16.5절 1 — UE -d3ddebug·
// -gpuvalidation, Sandbox --gpu-validation과 같은 이름).
constexpr rocks::StringView GraphicsValidationArgument = "--graphics-validation";
constexpr rocks::StringView GpuValidationArgument = "--gpu-validation";
// 자동 로드 파일을 보지 않고 홈 창으로 시작한다(43장 STD263 — UE -norecentproject).
constexpr rocks::StringView NoRecentProjectArgument = "--no-recent-project";
// 자동 로드를 건너뛰는 인자다: 시험·캡처·명령 모드가 사람의 "Load on Startup"에 따라 달라지지
// 않는다.
constexpr rocks::StringView AutoLoadSkipArguments[] = {
    SelfTestArgument, SnapshotArgument, NoRecentProjectArgument, rocks::editor::StrataRunArgument};
// self-test가 Inspector에 보일지 볼 게임 타입 인자다(30.4절 9 ST7e2 — `--self-test-type=<도구
// 이름>`).
constexpr rocks::StringView SelfTestTypeArgument = "--self-test-type=";
// 다시 빌드가 쓰는 이 Strata의 빌드 구성 이름이다(SDK 구성 — Asan·Coverage는 Debug, 30.4절 7
// ST7d3).
constexpr rocks::StringView StrataBuildConfiguration = ROCKS_BUILD_DEBUG         ? "Debug"
                                                       : ROCKS_BUILD_DEVELOPMENT ? "Development"
                                                                                 : "Release";
// 시작 화면 제목·버전 칸이다(Docs/Design/SplashScreen 6.1절 — 프로젝트가 생기면 " — <프로젝트>").
constexpr rocks::TextLiteral SplashTitle = rocks::Invariant("Rocks Strata");
constexpr rocks::StringView SplashVersionPrefix = "Rocks Engine ";
// 버전 칸 글자의 byte 상한이다(접두와 "65535.65535.65535"가 들어간다).
constexpr rocks::usize SplashVersionBytes = 64;
// 엔진 폴더 경로의 byte 상한이다(FindEngineDirectory).
constexpr rocks::usize EngineDirectoryBytes = 4096;
// 시작 진행 단계다(Docs/Design/SplashScreen 7.2a절 개정 12). Shaders·FirstFrame은 셸이
// enterStartupStage로 넘긴다(장치 생성·lane 시작 작업의 셰이더 컴파일이 Shaders다).
constexpr rocks::splash::StartupStep StrataStartupSteps[] = {
    rocks::splash::StartupStep::HostServices, rocks::splash::StartupStep::Content,
    rocks::splash::StartupStep::Shaders, rocks::splash::StartupStep::FirstFrame};
// 시작 단계 보정 프로필(SplashScreen 8.2절)의 루트 기준 경로·대상 이름·경로 칸 크기다. 프로젝트가
// 있으면 프로젝트 폴더, 없으면 엔진 폴더가 루트다.
constexpr rocks::StringView StrataStartupProfileRelative = "Saved/Startup/StartupProfile.json";
constexpr rocks::StringView StrataStartupProfileTarget = "RocksStrata";
constexpr rocks::usize StrataStartupProfilePathBytes = EngineDirectoryBytes + 64;
// 그래픽 backend 선택이다(`--graphics=D3D11` 등 — BackendName 철자,
// Docs/Design/RocksStrata 16.12절).
constexpr rocks::StringView GraphicsArgument = "--graphics=";
// 플랫폼 기본 backend다(Windows D3D12, 그 밖 Vulkan — 전처리기 분기는 native backend 폴더만 쓴다).
constexpr rocks::graphics::Backend DefaultGraphicsBackend =
    ROCKS_PLATFORM_WINDOWS ? rocks::graphics::Backend::D3D12 : rocks::graphics::Backend::Vulkan;

// Output Log 패널이 쥐는 최근 로그 건수다(Docs/Design/RocksStrata 21장 STD38 — 가장 오래된 것부터
// 덮는다).
constexpr rocks::usize StrataOutputLogCapacity = 10000;

// 호스트 종료 코드다(셸 종료 코드는 그대로 돌려준다 — 이 값들은 셸에 닿기 전 실패).
constexpr int ShaderHostFailed = 20;
constexpr int ShellLoadFailed = 21;
constexpr int ShellMissing = 22;
constexpr int GraphicsBackendFailed = 23;
constexpr int FeatureLoadFailed = 25;
constexpr int SettingsFailed = 26;
// 에디터 UI 언어의 TextService를 시작하지 못했다(Docs/Design/Localization 8.3절 — 원인은 Error
// 로그).
constexpr int TextServiceFailed = 27;

// 셸과 함께 적재하는 기능 모듈이다(Docs/Design/RocksStrata 22장 STD46 — 각 모듈이 Startup에서 셸
// 확장을 등록한다). 셸 뒤·Freeze 앞에 적재한다(동적 폐포 모듈의 셰이더 타입 등록 자리).
constexpr rocks::StringView StrataFeatureModules[] = {
    "AssetBrowser",  "LevelEditor",   "Inspector",        "SettingsEditor",
    "GraphView",     "TerrainEditor", "EditorMaterial",   "EditorMesh",
    "EditorTexture", "EditorAudio",   "EditorThumbnails", "TranslationEditor"};

// 에디터가 싣는 엔진 런타임 리플렉션 모듈이다(40.14절 7 — UE 에디터가 엔진 런타임 모듈을 시작
// 때 싣는 것과 같다). 셸 뒤·기능 모듈 앞에 시작해 Freeze 전에 타입·설정 절·셰이더 타입이
// 갖춰진다.
constexpr rocks::StringView StrataRuntimeModules[] = {"Abilities",
                                                      "AbilityCues",
                                                      "AbilityFeatures",
                                                      "Ai",
                                                      "EngineAudio",
                                                      "EnginePlume",
                                                      "GameFeatures",
                                                      "GameplayDebugger",
                                                      "GameplayInteractions",
                                                      "GameplayStateTree",
                                                      "ModularGameplay",
                                                      "NetGame",
                                                      "Plume",
                                                      "PlumeSchema",
                                                      "SaveGame",
                                                      "ScriptRuntime",
                                                      "ScriptWorld",
                                                      "SmartObjects",
                                                      "StateTree",
                                                      "StaticLighting",
                                                      "StaticLightingWorld",
                                                      "SubtitleUi",
                                                      "Terrain",
                                                      "UiBudgetModels",
                                                      "UiScreens",
                                                      "UiWidget",
                                                      "UiWorld",
                                                      "WorldConditions",
                                                      "WorldIntegration",
                                                      "WorldStreaming"};

// 붙인 프로젝트 게임 모듈이 엔진 모듈 묶음과 함께 시작했는지 모듈마다 기록한다(Docs/Design/
// RocksStrata 30.4절 6 — 완료 확인 근거). 붙인 행은 로더 테이블의 마지막 AttachedModuleCount()개다.
void ReportProjectModules(const rocks::launch::ProjectInfo& project,
                          rocks::ModuleLoader& modules) noexcept {
    if (project.modules != rocks::launch::ProjectModulesState::Attached) {
        return;
    }

    const rocks::ModuleTable table = modules.Table();
    for (rocks::usize index = table.Size() - modules.AttachedModuleCount(); index < table.Size();
         ++index) {
        const rocks::StringView name(table[index].name);
        if (modules.IsStarted(name)) {
            rocks::Log::Info(rocks::editor::LogRocksStrata,
                             "Project {Project} module {Module} started", project.name, name);
        } else {
            rocks::Log::Warning(rocks::editor::LogRocksStrata,
                                "Project {Project} module {Module} did not start with the engine "
                                "modules (loading phase or on-request module)",
                                project.name, name);
        }
    }
}

bool HasArgument(rocks::Span<const rocks::StringView> arguments,
                 rocks::StringView wanted) noexcept {
    for (const rocks::StringView argument : arguments) {
        if (argument == wanted) {
            return true;
        }
    }

    return false;
}

// `<prefix><값>` 꼴 인자의 값이다(첫 것 — 없으면 빈 view). 값은 arguments를 빌린다.
rocks::StringView ArgumentValue(rocks::Span<const rocks::StringView> arguments,
                                rocks::StringView prefix) noexcept {
    for (const rocks::StringView argument : arguments) {
        if (argument.StartsWith(prefix, rocks::StringComparison::CaseSensitive)) {
            return argument.SliceBytes(prefix.ByteCount(),
                                       argument.ByteCount() - prefix.ByteCount());
        }
    }

    return {};
}

// `--graphics=<이름>` 값이다(없으면 플랫폼 기본, 모르는 이름은 Error와 함께 실패).
rocks::Result<rocks::graphics::Backend>
SelectGraphicsBackend(rocks::Span<const rocks::StringView> arguments) noexcept {
    for (const rocks::StringView argument : arguments) {
        if (!argument.StartsWith(GraphicsArgument)) {
            continue;
        }

        const rocks::StringView name = argument.SliceBytes(
            GraphicsArgument.ByteCount(), argument.ByteCount() - GraphicsArgument.ByteCount());
        auto parsed = rocks::graphics::ParseBackendName(name);
        if (!parsed || rocks::graphics::BackendModuleName(parsed.Value()).IsEmpty()) {
            rocks::Log::Error(rocks::editor::LogRocksStrata,
                              "Unknown or unavailable graphics backend '{Backend}'", name);
            return rocks::Result<rocks::graphics::Backend>::Failure(
                rocks::ErrorCode::InvalidArgument);
        }

        return parsed;
    }

    return rocks::Result<rocks::graphics::Backend>::Success(DefaultGraphicsBackend);
}

// 그래픽 backend·셸·런타임·기능 모듈을 이름으로 싣는다(Docs/Design/RocksStrata 16.12절·22장 STD46·
// 40.14절 7). 모듈마다 시작 진행 문구를 단다(SplashScreen 7.2a절 — 구간은 이 함수 안에서 닫혀 셸
// 시작 전에 끝난다). 성공이면 0, 실패면 호스트 종료 코드다(원인은 Error 로그).
int LoadStrataModules(rocks::ModuleLoader& modules, rocks::graphics::Backend backend,
                      rocks::graphics::GraphicsBackendRegistry& registry) noexcept {
    rocks::splash::StartupModuleLoads loads(
        2 + rocks::Span<const rocks::StringView>(StrataRuntimeModules).Size() +
        rocks::Span<const rocks::StringView>(StrataFeatureModules).Size());
    const rocks::StringView backendModule = rocks::graphics::BackendModuleName(backend);
    loads.Loading(backendModule);
    const rocks::ModuleLoadReport backendLoaded = modules.Load(backendModule);
    if (!backendLoaded.IsOk() || registry.Factory(backend) == nullptr) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The graphics backend module {Module} could not provide a device factory "
                          "({Message})",
                          backendModule, rocks::StringView(backendLoaded.message));
        return GraphicsBackendFailed;
    }

    loads.Loading(rocks::editor::EditorShell::ModuleName);
    const rocks::ModuleLoadReport loaded = modules.Load(rocks::editor::EditorShell::ModuleName);
    if (!loaded.IsOk()) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The shell module could not load: {Module} at {Stage}: {Message}",
                          rocks::StringView(loaded.failed), rocks::StringView(loaded.stage),
                          rocks::StringView(loaded.message));
        return ShellLoadFailed;
    }

    for (const rocks::StringView runtime : StrataRuntimeModules) {
        loads.Loading(runtime);
        const rocks::ModuleLoadReport runtimeLoaded = modules.Load(runtime);
        if (!runtimeLoaded.IsOk()) {
            rocks::Log::Error(rocks::editor::LogRocksStrata,
                              "The runtime module {Runtime} could not load: {Module} at {Stage}: "
                              "{Message}",
                              runtime, rocks::StringView(runtimeLoaded.failed),
                              rocks::StringView(runtimeLoaded.stage),
                              rocks::StringView(runtimeLoaded.message));
            return FeatureLoadFailed;
        }
    }

    for (const rocks::StringView feature : StrataFeatureModules) {
        loads.Loading(feature);
        const rocks::ModuleLoadReport featureLoaded = modules.Load(feature);
        if (!featureLoaded.IsOk()) {
            rocks::Log::Error(rocks::editor::LogRocksStrata,
                              "The feature module {Feature} could not load: {Module} at {Stage}: "
                              "{Message}",
                              feature, rocks::StringView(featureLoaded.failed),
                              rocks::StringView(featureLoaded.stage),
                              rocks::StringView(featureLoaded.message));
            return FeatureLoadFailed;
        }
    }

    return 0;
}

// 호스트 범위 진행 중계다(Docs/Design/RocksStrata 28장 STD98, ProgressReporting 7.1절). 켜지
// 못하면 Warning이고 끄지 않는다.
class StrataProgressHub {
public:
    explicit StrataProgressHub(rocks::Allocator& allocator) noexcept {
        auto started = rocks::ProgressHub::Get().Initialize(allocator, {});
        if (!started) {
            rocks::Log::Warning(rocks::editor::LogRocksStrata,
                                "The progress hub could not start ({Error}); progress is not shown",
                                rocks::ErrorCodeName(started.Error()));
            return;
        }

        running_ = true;
    }

    ~StrataProgressHub() noexcept {
        if (running_) {
            rocks::ProgressHub::Get().Shutdown();
        }
    }

    StrataProgressHub(const StrataProgressHub&) = delete;
    StrataProgressHub& operator=(const StrataProgressHub&) = delete;

private:
    bool running_ = false;
};

// 시작 화면과 시작 진행이다(Docs/Design/RocksStrata 16.14절, SplashScreen 7.2a절). 셸 넘기기
// 콜백의 context다. 셸까지 가지 못하고 끝나면 소멸자가 시작 진행을 Abandoned로 닫고 시작 화면을
// 닫는다.
struct StrataSplash {
    StrataSplash() noexcept = default;
    StrataSplash(const StrataSplash&) = delete;
    StrataSplash& operator=(const StrataSplash&) = delete;

    ~StrataSplash() noexcept {
        FinishStartup(rocks::ProgressOutcome::Abandoned);
    }

    void Enter(rocks::splash::StartupStep step) noexcept {
        if (startup) {
            startup.Value().Enter(step);
        }
    }

    // 셸이 넘기는 시작 단계다(SplashScreen 7.2a절 개정 12): Shaders에서 단계 계수를 만들어 셰이더
    // 준비 진행(공급자의 아무 스레드)을 잇고, FirstFrame에서 떼고 넘어간다. 시작 진행이 이미
    // 닫혔으면(셸을 다시 돌린 실행) 아무 일도 하지 않는다.
    void EnterShellStage(rocks::editor::ShellStartupStage stage) noexcept {
        if (!startup) {
            return;
        }

        switch (stage) {
        case rocks::editor::ShellStartupStage::Shaders:
            Enter(rocks::splash::StartupStep::Shaders);
            if (shaders == nullptr || shaderProgressAttached) {
                return;
            }

            if (auto counter = startup.Value().MakeStepCounter(0)) {
                shaderCounter = rocks::Move(counter.Value());
            }

            shaders->SetPreparationProgress({&ShaderJobsAdded, &ShaderJobsFinished, this});
            shaderProgressAttached = true;
            return;
        case rocks::editor::ShellStartupStage::FirstFrame:
            DetachShaderProgress();
            Enter(rocks::splash::StartupStep::FirstFrame);
            return;
        }
    }

    // 셰이더 준비 진행을 뗀다(셰이더 호스트를 만든 범위가 끝날 때도 부른다). 두 번째부터는 아무
    // 일도 하지 않는다.
    void DetachShaderProgress() noexcept {
        if (!shaderProgressAttached) {
            return;
        }

        shaders->SetPreparationProgress({});
        shaderProgressAttached = false;
        // 뗀 뒤에는 받는 곳이 불리지 않으므로 계수를 놓는다(시작 진행보다 먼저).
        shaderCounter = rocks::ProgressCounter();
        rocks::Log::Info(rocks::editor::LogRocksStrata,
                         "Startup shader preparation reported {Finished} of {Added} shader job(s)",
                         shaderJobsFinished.Load<rocks::platform::MemoryOrder::Acquire>(),
                         shaderJobsAdded.Load<rocks::platform::MemoryOrder::Acquire>());
    }

    static void ShaderJobsAdded(void* context, rocks::uint64 jobs) noexcept {
        auto& self = *static_cast<StrataSplash*>(context);
        (void)self.shaderJobsAdded.FetchAdd<rocks::platform::MemoryOrder::AcquireRelease>(jobs);
        self.shaderCounter.AddTotal(jobs);
    }

    static void ShaderJobsFinished(void* context, rocks::uint64 jobs) noexcept {
        auto& self = *static_cast<StrataSplash*>(context);
        (void)self.shaderJobsFinished.FetchAdd<rocks::platform::MemoryOrder::AcquireRelease>(jobs);
        self.shaderCounter.Add(jobs);
    }

    void FinishStartup(rocks::ProgressOutcome outcome) noexcept {
        if (startup) {
            startup.Value().Finish(outcome);
            startup = rocks::NullOpt;
        }
    }

    rocks::Optional<rocks::splash::SplashScreen> screen;
    rocks::Optional<rocks::splash::StartupProgress> startup;
    // 셸이 숨긴 주 창을 처음 그렸다(넘기기 판정의 첫 호출 — MarkReady 시점).
    bool ready = false;
    // 셰이더 준비 진행을 받는 셰이더 호스트다(만든 뒤 걸고, 그 범위가 끝나기 전에 뗀다).
    rocks::ui::StandaloneShaderHost* shaders = nullptr;
    // Shaders 단계의 계수와 받은 job 수(로그용)다. 받는 곳은 공급자 스레드에서 불린다.
    rocks::ProgressCounter shaderCounter;
    rocks::platform::Atomic<rocks::uint64> shaderJobsAdded{0};
    rocks::platform::Atomic<rocks::uint64> shaderJobsFinished{0};
    bool shaderProgressAttached = false;
};

// 셸이 넘기는 시작 단계를 시작 진행에 잇는다(16.14절).
void EnterShellStartupStage(void* context, rocks::editor::ShellStartupStage stage) noexcept {
    static_cast<StrataSplash*>(context)->EnterShellStage(stage);
}

// 셸이 숨긴 주 창을 그린 뒤 부른다. 처음 불릴 때 준비 시점을 찍는다(SP5 — 최소 표시 대기를 단계
// 시간에서 뺀다).
bool CanHideSplash(void* context) noexcept {
    auto& splash = *static_cast<StrataSplash*>(context);
    if (!splash.ready) {
        splash.ready = true;
        if (splash.startup) {
            splash.startup.Value().MarkReady();
        }
    }

    return splash.screen.Value().CanHide();
}

// 시작 진행을 닫고 시작 화면을 닫는다. 첫 그리기 전에 닫히면(주 창 닫힘·프레임 실패) Abandoned다.
void HideSplash(void* context) noexcept {
    auto& splash = *static_cast<StrataSplash*>(context);
    splash.FinishStartup(splash.ready ? rocks::ProgressOutcome::Succeeded
                                      : rocks::ProgressOutcome::Abandoned);
    splash.screen.Value().Hide();
}

// 시작 진행(시작 작업·단계 구간)을 열어 그 상태 소스를 desc에 준다(SplashScreen 7.2a절). 진행
// 중계가 켜져 있지 않으면 진행 없이(막대 불확정) 띄운다. 진행 문구는 에디터 UI 언어 문맥으로 푼다.
void BeginStrataStartup(StrataSplash& splash, rocks::Allocator& allocator,
                        rocks::StringView profileRoot,
                        const rocks::TextContextSnapshot& textContext,
                        rocks::splash::SplashShowDesc& desc) noexcept {
    const rocks::Text appTitle = SplashTitle;
    rocks::splash::StartupProgressDesc startupDesc;
    startupDesc.appTitle = &appTitle;
    startupDesc.steps = rocks::Span<const rocks::splash::StartupStep>(StrataStartupSteps);
    char profilePath[StrataStartupProfilePathBytes];
    rocks::FixedStringBuilder profile{rocks::Span<char>(profilePath)};
    if (profile.TryAppendFormat("{}/{}", profileRoot, StrataStartupProfileRelative)) {
        startupDesc.profilePath = profile.View();
        startupDesc.profileTarget = StrataStartupProfileTarget;
    } else {
        rocks::Log::Debug(rocks::editor::LogRocksStrata,
                          "The startup profile path is too long; step weights are not calibrated");
    }

    auto begun = rocks::splash::StartupProgress::Begin(allocator, startupDesc);
    if (!begun) {
        rocks::Log::Debug(rocks::editor::LogRocksStrata,
                          "Startup progress is not reported: {Error}",
                          rocks::ErrorCodeName(begun.Error()));
        return;
    }

    if (auto source = begun.Value().MakeSplashSource(allocator, textContext)) {
        desc.source = source.Value();
    } else {
        rocks::Log::Warning(rocks::editor::LogRocksStrata,
                            "The splash screen shows no startup progress: {Error}",
                            rocks::ErrorCodeName(source.Error()));
    }

    splash.startup = rocks::Move(begun.Value());
}

// Strata 시작 화면을 띄운다(Docs/Design/RocksStrata 16.14절, SplashScreen SP4). 띄우지 않기로
// 했으면 비어 있고(사유는 Debug 로그), 못 띄웠으면 Warning 뒤 비어 있다(시작은 계속한다). 띄웠으면
// 시작 진행의 HostServices 단계에 들어가 있다.
void ShowStrataSplash(StrataSplash& splash, rocks::Allocator& allocator, bool unattended,
                      bool noSplash, rocks::StringView projectDirectory,
                      const rocks::TextContextSnapshot& textContext) noexcept {
    rocks::splash::SplashVisibilityInput input = rocks::splash::MakeSplashVisibilityInput();
    input.interactiveHost = true;
    input.opensMainWindow = !unattended;
    input.unattended = unattended;
    input.noSplashOption = noSplash;
    // ui.splash.* 설정은 Strata에 설정 문맥이 붙을 때 읽는다(16.14절).
    input.settingsEnabled = true;
    input.desktop = rocks::platform::QueryDesktopSessionState();
    const rocks::splash::SplashSkipReason reason = rocks::splash::DecideSplashVisibility(input);
    if (reason != rocks::splash::SplashSkipReason::None) {
        rocks::Log::Debug(rocks::editor::LogRocksStrata,
                          "The splash screen is not shown ({Reason})",
                          rocks::splash::SplashSkipReasonName(reason));
        return;
    }

    char engineDirectory[EngineDirectoryBytes];
    auto found = rocks::FindEngineDirectory(rocks::Span<char>(engineDirectory));
    if (!found) {
        rocks::Log::Warning(
            rocks::editor::LogRocksStrata,
            "The splash screen is not shown: the engine folder was not found ({Error})",
            rocks::ErrorCodeName(found.Error()));
        return;
    }

    const rocks::StringView engine(engineDirectory, found.Value());
    char versionText[rocks::EngineVersion::TextBytes];
    const rocks::usize versionLength = rocks::build::CurrentEngineVersion().ToChars(versionText);
    char versionBytes[SplashVersionBytes];
    rocks::FixedStringBuilder version{rocks::Span<char>(versionBytes)};
    if (!version.TryAppendFormat("{}{}", SplashVersionPrefix,
                                 rocks::StringView(versionText, versionLength))) {
        rocks::Log::Warning(rocks::editor::LogRocksStrata,
                            "The splash version text does not fit; the version is not shown");
        version.Clear();
    }
    const rocks::splash::SplashTextValue texts[] = {
        {rocks::splash::SplashTextSlot::Title, SplashTitle.Source()},
        {rocks::splash::SplashTextSlot::Version, version.View()},
    };
    rocks::splash::SplashShowDesc desc;
    desc.kind = rocks::splash::SplashKind::Strata;
    desc.engineDirectory = engine;
    desc.texts = texts;
    BeginStrataStartup(splash, allocator, projectDirectory.IsEmpty() ? engine : projectDirectory,
                       textContext, desc);
    auto shown = rocks::splash::SplashScreen::Show(allocator, desc);
    if (!shown) {
        rocks::Log::Warning(rocks::editor::LogRocksStrata,
                            "The splash screen could not be shown ({Error})",
                            rocks::ErrorCodeName(shown.Error()));
        // 진행을 보일 곳이 없으니 시작 작업을 닫는다(끝까지 간 시작이 아니다).
        splash.FinishStartup(rocks::ProgressOutcome::Abandoned);
        return;
    }

    splash.screen = rocks::Move(shown.Value());
    splash.Enter(rocks::splash::StartupStep::HostServices);
}

// Strata의 두 TextService다(Docs/Design/Localization 8.3절 "호스트 연결"·8.4절).
struct StrataTextServices {
    // 에디터 UI 언어다(루트는 엔진만 — 프로젝트 언어는 게임 미리보기 서비스가 읽는다).
    rocks::UniquePtr<rocks::TextService> ui;
    // Tryout 게임 글의 언어다(8.4절 "구현(LZ3f3)" — 엔진과 연 프로젝트 루트, 원문 시작, 셸이 Tryout
    // 시작 때 internationalization.preview_culture로 고른다).
    rocks::UniquePtr<rocks::TextService> preview;
};

// Strata의 두 TextService를 만든다. 에디터 UI 서비스의 설정 값은 에디터 설정
// internationalization.editor_culture이고(BootStrataSettings 뒤 — Region & Language 절의 Editor
// Language, 게임 언어 설정과 따로다), 실행 중 바뀌면 셸의 설정 sync 지점(ShellSettingsSync)에서
// 따라간다(8.3절 "설정 따르기", 8.4절 LZ5e5a3). 사람 없는 실행(self-test·
// snapshot)은 화면이 기계의 OS 언어에 따라 달라지지 않게 OS 목록을 쓰지 않는다. 엔진 폴더는 한 번
// 찾는다 — 찾지 못하거나 서비스를 만들 수 없으면 Error 로그와 그 오류다. 개발 빌드는 두 서비스 모두
// 번역 파일을 감시해 같은 sync 지점에서 다시 게시한다(8.3절 "파일 감시와 재게시").
rocks::Result<StrataTextServices>
StartStrataTextServices(rocks::Span<const rocks::StringView> arguments, bool unattended,
                        rocks::StringView projectDirectory,
                        rocks::config::ConfigContext& config) noexcept {
    char engineDirectory[EngineDirectoryBytes];
    auto found = rocks::FindEngineDirectory(rocks::Span<char>(engineDirectory));
    if (!found) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The engine folder was not found for the text service ({Error})",
                          rocks::ErrorCodeName(found.Error()));
        return rocks::Result<StrataTextServices>::Failure(found.Error());
    }

    const rocks::StringView engineDir(engineDirectory, found.Value());
    rocks::HostTextServiceDesc uiDesc;
    uiDesc.engineDir = engineDir;
    uiDesc.arguments = arguments;
    // 처음 값도 에디터 설정에서 읽는다(설정 시작 때 EditorFramework의 RegisterSettings가
    // RegionAndLanguageSettings를 등록했다 — 없으면 시작 실패).
    uiDesc.cultureSettingName = rocks::editor::EditorCultureSettingName;
    uiDesc.formatCultureSettingName = rocks::editor::EditorFormatCultureSettingName;
    // 에디터는 번역이 없는 지역의 표기도 쓴다(Localization 8.8절 — UE 에디터와 같다).
    uiDesc.osFormats = rocks::OsFormatCultureUse::Any;
    uiDesc.useOsLanguages = !unattended;
    uiDesc.config = &config;
    // 코드 문구 등록부는 게임 문구 원문까지 있는 게임 미리보기 서비스가 채운다(Localization 7.3절).
    uiDesc.fillsCodeTextRegistry = false;
    // 실패 원인은 StartHostTextService가 Error로 남겼다.
    auto ui = rocks::StartHostTextService(uiDesc);
    if (!ui) {
        return rocks::Result<StrataTextServices>::Failure(ui.Error());
    }

    // 게임 미리보기는 명령줄·설정·OS 언어를 보지 않는다(언어는 Tryout 시작 때 고른다).
    rocks::HostTextServiceDesc previewDesc;
    previewDesc.role = rocks::HostTextServiceRole::GamePreview;
    previewDesc.engineDir = engineDir;
    previewDesc.projectDir = projectDirectory;
    previewDesc.useOsLanguages = false;
    previewDesc.config = &config;
    auto preview = rocks::StartHostTextService(previewDesc);
    if (!preview) {
        return rocks::Result<StrataTextServices>::Failure(preview.Error());
    }

    StrataTextServices services;
    services.ui = rocks::Move(ui.Value());
    services.preview = rocks::Move(preview.Value());
    return rocks::Result<StrataTextServices>::Success(rocks::Move(services));
}

// 사람 없는 실행(self-test·snapshot·명령 모드)은 시스템 오류 대화상자를 띄우지 않는다(16.5절 1,
// 40.14절 1).
void Configure(rocks::Span<const rocks::StringView> arguments,
               rocks::launch::ApplicationSettings& settings) noexcept {
    if (HasArgument(arguments, SelfTestArgument) || HasArgument(arguments, SnapshotArgument) ||
        rocks::editor::IsStrataCommandRun(arguments)) {
        settings.suppressSystemErrorDialogs = true;
    }
}

// 부트 순서만 쥔다(Docs/Design/RocksStrata 16.5절): 셰이더 호스트 1단계(붙이기·엔진 모듈 묶음 시작)
// → 셸 모듈 적재(동적 폐포 모듈의 셰이더 타입 등록 자리) → Freeze → 셸 실행 → 종료.
int Run(rocks::launch::ApplicationContext& context) noexcept {
    // 명령 모드는 로그 고리·설정·현지화 서비스·시작 화면·그래픽·셸 없이 갈린다(40.14절 1).
    if (rocks::editor::IsStrataCommandRun(context.Arguments())) {
        return rocks::editor::RunStrataCommand(context);
    }

    // Output Log 패널이 읽는 최근 로그 고리를 가장 먼저 도구 로그에 단다(21장 STD38 — 셰이더
    // 호스트·backend·셸 적재 로그도 보인다). 달지 못하면 Warning이고 셸은 안내 패널을 연다(STD40).
    rocks::LogSystem* const toolLog = context.ToolLog();
    rocks::SharedPtr<rocks::RingLogSink> logSink;
    if (toolLog == nullptr) {
        rocks::Log::Warning(rocks::editor::LogRocksStrata,
                            "No tool log is running; the Output Log panel shows no log output");
    } else if (auto made =
                   rocks::RingLogSink::Create(context.DefaultAllocator(), StrataOutputLogCapacity);
               !made) {
        rocks::Log::Warning(rocks::editor::LogRocksStrata,
                            "The Output Log ring could not be created ({Error})",
                            rocks::ErrorCodeName(made.Error()));
    } else if (auto added = toolLog->AddSink(*made.Value()); !added) {
        rocks::Log::Warning(rocks::editor::LogRocksStrata,
                            "The Output Log ring could not be attached to the tool log ({Error})",
                            rocks::ErrorCodeName(added.Error()));
    } else {
        logSink = made.Value();
    }

    // 셸이 끝난 뒤(이 함수를 떠날 때) 고리를 뗀다. 고리 자체는 logSink·셸 인자가 쥔다. 떼지 못하면
    // (출력 스레드가 sink에서 돌아오지 않음 — Busy) 등록된 채 부수지 않게 일부러 놓지 않는다(누수 —
    // 프로세스 끝까지 산다).
    struct LogSinkScope {
        rocks::LogSystem* logs;
        rocks::SharedPtr<rocks::RingLogSink>& sink;
        ~LogSinkScope() {
            if (!sink) {
                return;
            }

            if (auto removed = logs->RemoveSink(*sink); !removed) {
                rocks::Log::Error(rocks::editor::LogRocksStrata,
                                  "The Output Log ring could not be detached ({Error}); it is kept "
                                  "alive until the process ends",
                                  rocks::ErrorCodeName(removed.Error()));
                alignas(rocks::SharedPtr<rocks::RingLogSink>) static unsigned char
                    abandoned[sizeof(rocks::SharedPtr<rocks::RingLogSink>)];
                ::new (abandoned) rocks::SharedPtr<rocks::RingLogSink>(sink);
            }
        }
    } logSinkScope{toolLog, logSink};
    const rocks::Span<const rocks::StringView> arguments = context.Arguments();
    rocks::editor::EditorShellArgs args;
    if (logSink) {
        args.logs = toolLog;
        args.logSink = logSink;
    }

    args.allocator = &context.DefaultAllocator();
    args.modules = &context.Modules();
    args.selfTest = HasArgument(arguments, SelfTestArgument);
    args.snapshot = HasArgument(arguments, SnapshotArgument);
    args.homeTest = HasArgument(arguments, HomeTestArgument);
    args.frameStats = HasArgument(arguments, FrameStatsArgument);
    args.graphicsValidation = HasArgument(arguments, GraphicsValidationArgument);
    args.gpuValidation = HasArgument(arguments, GpuValidationArgument);
    args.selfTestType = ArgumentValue(arguments, SelfTestTypeArgument);
    // 시작 레벨이다(38장 STD204 — UE 명령줄 맵 토큰).
    args.startupLevel = ArgumentValue(arguments, rocks::editor::StartupLevelArgument);
    // 프로젝트는 Launch가 풀었다(30.4절 6 — 위치 인자·기술자·게임 모듈 붙이기). 풀지 못한 인자는
    // Launch가 Error와 ShellProjectOpenFailedExitCode로 이미 끝냈다.
    const rocks::launch::ProjectInfo& project = context.Project();
    args.projectDirectory = project.directory;
    args.projectName = project.name;
    // Tryout이 프로젝트 Editor 타깃 출력의 Sparks 목록을 찾는다(ScriptRuntime 35장 32.93절 f-D1).
    args.buildConfiguration = StrataBuildConfiguration;
    // 다시 띄우기(다시 빌드 뒤·다른 프로젝트로)가 쓰는 이 실행 파일과 원래 인자다(30.4절 7·8).
    args.executablePath = rocks::ProcessCommandLine::Get().ExecutablePath();
    args.launchArguments = arguments;
    // 게임 모듈을 붙이지 못했다(Launch가 Warning을 남겼다). 사람이 보는 실행은 셸이 다시 빌드 창을
    // 띄우고(30.4절 7 ST7d3), 사람 없는 실행은 끝낸다(STD124). 플러그인 대조 실패(단계 "Plugins")의
    // 문구는 이미 다시 빌드를 안내하므로 안내를 덧붙이지 않는다.
    if (project.modules == rocks::launch::ProjectModulesState::Failed &&
        (args.selfTest || args.snapshot)) {
        const rocks::StringView message(project.report.message);
        if (rocks::StringView(project.report.stage) == rocks::ProjectManifestPluginsStage) {
            rocks::Log::Error(rocks::editor::LogRocksStrata,
                              "The game modules of project {Project} could not be loaded ({Code}): "
                              "{Message}",
                              project.name, rocks::ModuleLoadCodeName(project.report.code),
                              message);
        } else {
            rocks::Log::Error(rocks::editor::LogRocksStrata,
                              "The game modules of project {Project} could not be loaded ({Code}): "
                              "{Message}; rebuild the project's Editor target",
                              project.name, rocks::ModuleLoadCodeName(project.report.code),
                              message);
        }

        return rocks::editor::ShellProjectModulesIncompatibleExitCode;
    }

    if (project.modules == rocks::launch::ProjectModulesState::Failed) {
        args.projectRebuild = rocks::editor::ShellProjectRebuild{
            .failed = true,
            .projectDirectory = project.directory,
            .projectName = project.name,
            .reason = rocks::StringView(project.report.message),
            .expectedModules = project.expectedModules,
            .configuration = StrataBuildConfiguration,
        };
    }

    // 설정 문맥을 세운다(30.4절 9 ST7e1 — 프로젝트 설정 층, 셸보다 오래 산다). 시작 화면보다
    // 먼저다(ui.splash.* 자리). 실패는 BootStrataSettings가 기록했다.
    rocks::HostSettings settings(context.DefaultAllocator());
    // Tryout 설정 문맥도 같은 입력으로 세운다(39장 STD218 — 셸이 Play마다 부른다, 셸보다 오래
    // 산다).
    rocks::editor::StrataSettingsInput settingsInput{.unattended = args.selfTest || args.snapshot,
                                                     .projectDirectory = project.directory,
                                                     .projectName = project.name,
                                                     .arguments = arguments,
                                                     .allocator = &context.DefaultAllocator(),
                                                     .modules = &context.Modules()};
    if (!rocks::editor::BootStrataSettings(settings, settingsInput)) {
        return SettingsFailed;
    }

    args.settings = &settings.Context();
    args.bootTryoutSettings = &rocks::editor::BootStrataTryoutSettings;
    args.bootTryoutState = &settingsInput;
    // 에디터 UI 언어와 게임 미리보기 언어(Docs/Design/Localization 8.3절 "호스트 연결"·8.4절): 설정
    // 뒤, 시작 화면 전에 만든다. 에디터 UI 서비스만 기본 공급자로 설치한다(범위는 서비스보다 먼저
    // 닫힌다). 게임 미리보기 서비스는 셸이 Tryout 동안만 설치한다.
    auto textServices = StartStrataTextServices(arguments, args.selfTest || args.snapshot,
                                                args.projectDirectory, settings.Context());
    if (!textServices) {
        return TextServiceFailed;
    }

    const rocks::TextContextProviderScope textInstalled(textServices.Value().ui.Get());
    args.textService = textServices.Value().ui.Get();
    args.previewTextService = textServices.Value().preview.Get();
    // 진행 중계를 켠다(Docs/Design/RocksStrata 28장 STD98 — 시작 화면보다 먼저 켜고 셸이 끝난 뒤
    // 끈다). 켜지 못해도 시작은 계속한다(진행만 보이지 않는다).
    StrataProgressHub progressHub(context.DefaultAllocator());
    // 시작 화면은 부트 맨 앞에 띄우고 셸이 주 창 첫 프레임 뒤 닫는다(16.14절). 셸까지 가지 못하고
    // 끝나면 소멸자가 닫는다.
    StrataSplash splash;
    ShowStrataSplash(splash, context.DefaultAllocator(), args.selfTest || args.snapshot,
                     HasArgument(arguments, NoSplashArgument), args.projectDirectory,
                     textServices.Value().ui->Acquire());
    if (splash.screen) {
        args.splash = &splash;
        args.canHideSplash = &CanHideSplash;
        args.hideSplash = &HideSplash;
    }

    auto backend = SelectGraphicsBackend(arguments);
    if (!backend) {
        return GraphicsBackendFailed;
    }

    args.graphicsBackend = backend.Value();
    // 그래픽 backend 등록부다(16.12절). backend 모듈 Shutdown이 프로세스 끝 로더 종료에서도 이
    // 객체에 닿으므로 프로세스 수명이다. 서비스 등록은 셸이 끝나면 뗀다.
    static rocks::graphics::GraphicsBackendRegistry graphicsBackends;
    if (auto registered = context.Modules().Services().Register(graphicsBackends); !registered) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The graphics backend registry could not be registered ({Error})",
                          rocks::ErrorCodeName(registered.Error()));
        return GraphicsBackendFailed;
    }

    struct ServiceScope {
        rocks::ModuleLoader& modules;
        ~ServiceScope() {
            (void)modules.Services().Unregister(graphicsBackends);
        }
    } serviceScope{context.Modules()};

    // 셰이더 호스트 시작은 셰이더 타입 등록만 한다(컴파일은 셸의 lane 시작 — HostServices에 둔다).
    rocks::ui::StandaloneShaderHost shaderHost(context.Modules());
    if (!shaderHost.IsStarted()) {
        return ShaderHostFailed;
    }

    // 셸이 Shaders 단계에서 셰이더 준비 진행을 건다. 셰이더 호스트보다 먼저 뗀다(시작 화면은 더
    // 오래 산다).
    splash.shaders = &shaderHost;
    struct ShaderProgressScope {
        StrataSplash& splash;
        ~ShaderProgressScope() {
            splash.DetachShaderProgress();
            splash.shaders = nullptr;
        }
    } shaderProgressScope{splash};
    if (splash.screen) {
        args.enterStartupStage = &EnterShellStartupStage;
    }

    ReportProjectModules(project, context.Modules());

    splash.Enter(rocks::splash::StartupStep::Content);
    if (const int failed =
            LoadStrataModules(context.Modules(), args.graphicsBackend, graphicsBackends);
        failed != 0) {
        return failed;
    }

    // 셰이더 고정까지 Content다. 셸이 장치를 만들 때 Shaders, lane 시작 뒤 FirstFrame으로 넘긴다
    // (SplashScreen 7.2a절 개정 12).
    if (!shaderHost.Freeze()) {
        return ShaderHostFailed;
    }

    rocks::editor::EditorShell* shell =
        context.Modules().Find<rocks::editor::EditorShell>(rocks::editor::EditorShell::ModuleName);
    if (shell == nullptr) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The shell module loaded but has no shell");
        return ShellMissing;
    }

    return shell->RunShell(args);
}

const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription description{
        .name = "RocksStrata",
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .settings = {.toolLogging = rocks::launch::ToolLogging::Stderr},
        .configure = &Configure,
        .run = &Run,
        .opensProject = true,
        .projectOpenFailureExitCode = rocks::editor::ShellProjectOpenFailedExitCode,
        .autoLoadProjectFile = rocks::editor::ShellAutoLoadProjectFile,
        .autoLoadSkipArguments = AutoLoadSkipArguments};
    return description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
