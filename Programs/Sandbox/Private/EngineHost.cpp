#include "EngineHost.h"

#include "CookedSelfTestShaders.h"
#include "CookedTextureLibrary.h"
#include "EngineHostChild.h"
#include "FirstScreenGate.h"
#include "FrameGenerationScreenTest.h"
#include "GraphicsDeviceTraits.h"
#include "GraphicsSelfTest.h"
#include "InputEventLog.h"
#include "LevelChecks.h"
#include "MaterialSceneSelection.h"
#include "MaterialShowcaseExhibits.h"
#include "MaterialShowcaseLayout.h"
#include "MaterialShowcaseTour.h"
#include "MaterialShowcaseTrack.h"
#include "PngFile.h"
#include "SandboxWorldPanel.h"
#include "SandboxGame.h"
#include "SandboxShaders.h"
#include "StreamingCellsCapture.h"
#include "TextureStreamingCapture.h"
#include "TextureStreamingScreenTest.h"
#include "VolumeLightmapReport.h"
#include "SandboxGameHud.h"
#include "SkyCarrierViewport.h"
#include "SandboxInventory.h"
#include "SandboxMenuScreens.h"
#include "ScreenHost.h"

#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Camera/CameraComponent.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Collision/CollisionSettings.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <AssetRuntime/CookedManifest.h>
#include <Engine/AppLifecyclePump.h>
#include <Engine/Engine.h>
#include <Engine/ModuleStartProgress.h>
#include <Engine/SplashSettings.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAssets/HostCookedTexts.h>
#include <GameFonts/GameFontService.h>
#include <UiWorld/EngineFontSettings.h>
#include <UiWorld/GameInputFilter.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSubsystem.h>
#include <UiWorld/UiAssetBrushes.h>
#include <UiWorld/PlayerScreenUi.h>
#include <UiWorld/PlayerTouchControls.h>
#include <Audio/AudioCapture.h>
#include <VoiceChat/VoiceCodec.h>
#include <WebBrowser/BrowserEngineRegistry.h>
#include <EngineAudio/AudioEngineHostOptions.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LevelPackageMap.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <HostConfig/HostSettings.h>
#include <Input/InputEvent.h>
#include <Input/InputSettings.h>
#include <Input/InputState.h>
#include <Launch/Application.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/ApkFile.h>
#include <Platform/Clock.h>
#include <Platform/CrashReporting.h>
#include <LogHost/LogHost.h>
#include <ModuleLoader/HostServices.h>
#include <Object/ObjectAccessContext.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Progress/ProgressHub.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Core/Optional.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <PlatformWindow/Window.h>
#include <Progress/ProgressCounter.h>
#include <RenderBase/CookedManifestShaderLibraries.h>
#include <RenderBase/ProjectShaderSettings.h>
#include <RenderData/TextureStreamingSettings.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <SplashScreen/SplashScreen.h>
#include <SplashScreen/StartupProgress.h>
#if SANDBOX_EDITOR_SOURCE
#include "MaterialShowcaseSupply.h"
#include "SandboxEditorSource.h"
#include "SourceShowcases.h"

#include <GraphicsTypes/GraphicsBackend.h>
#endif
#if SANDBOX_TRACE_ANALYSIS
#include <TraceAnalysis/TraceModel.h>
#endif
#if SANDBOX_SPARKS_DICTIONARY_EXPORT
#include <Core/Text/Path.h>
#include <RenderBase/RenderLane.h>
#include <SparksDictionaryExport/SparksDictionaryExport.h>
#endif
#include <Terrain/Polyte/TerrainPolyteGroupCounts.h>
#include <Terrain/Polyte/TerrainPolyteGroupState.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TextCatalog/HostTextService.h>
#include <TextCatalog/StartupCulture.h>
#include <TraceCapture/TraceLogSink.h>
#include <TraceCapture/TraceSession.h>
#include <TraceControl/TraceController.h>
#include <TraceControl/TraceSettings.generated.h>
#include <stdio.h>
#include <stdlib.h>

namespace sandbox {

namespace {

using namespace rocks;

// 엔진을 멈춘 뒤 trace sink를 빼기 전에 로그 출력 스레드를 기다리는 상한이다.
constexpr uint32 TraceLogFlushTimeoutMilliseconds = 2000;

// Sandbox 엔진 호스트의 로그 카테고리다.
inline constexpr LogCategory LogSandboxHost{"Sandbox"};

// 로컬 플레이어마다 PlayerController의 진동 합성 값을 그 패드에 쓴다(Docs/Design/InputActions
// 6.3절 출력). PlayerController가 없거나 끊겼으면 0이다. ControllerId가 음수인 플레이어는 쓰지
// 않는다(입력은 패드 0을 읽지만 패드 0의 진동 주인은 ControllerId 0이다 — 둘이 번갈아 쓰지 않게).
// 지난 프레임에 0이 아닌 값을 썼는데 이번에 아무도 쓰지 않은 패드(LocalPlayer 제거·인스턴스 정지)는
// 0으로 멈춘다. 연결되지 않은 패드(NotFound)·진동 없는 backend(Unsupported)는 조용히 넘긴다.
// 프레임마다 부른다(backend는 바뀐 값만 장치에 쓰고, Android는 이 호출에서 1초 one-shot을 다시
// 건다). 돌려주는 값은 이번에 0이 아닌 값을 쓴 패드 비트다.
uint32 WriteLocalPlayerMotors(GameInstanceClient& client, platform::GamepadBackend& gamepads,
                              uint32 previousActivePads) noexcept {
    uint32 writtenPads = 0;
    uint32 activePads = 0;
    auto written = client.WithInstance([&](GameInstance& instance) noexcept {
        World* world = instance.CurrentWorld();
        for (uint32 index = 0; index < instance.LocalPlayerCount(); ++index) {
            int32 controllerId = 0;
            ObjectHandle controller;
            (void)instance.WithLocalPlayer(instance.LocalPlayerAt(index),
                                           [&](LocalPlayer& player) noexcept {
                                               controllerId = player.ControllerId();
                                               controller = player.PlayerControllerHandle();
                                           });
            if (controllerId < 0 || static_cast<uint32>(controllerId) >= input::MaxGamepads) {
                continue;
            }

            const auto gamepad = static_cast<uint32>(controllerId);
            input::MotorValues motors;
            if (world != nullptr && !controller.IsNull() && world->HasActor(controller)) {
                (void)world->With<PlayerController>(
                    controller,
                    [&motors](PlayerController& value) noexcept { motors = value.MotorOutput(); });
            }

            (void)gamepads.SetMotors(gamepad, motors);
            writtenPads |= 1u << gamepad;
            if (!(motors == input::MotorValues{})) {
                activePads |= 1u << gamepad;
            }
        }
    });
    (void)written;
    for (uint32 gamepad = 0; gamepad < input::MaxGamepads; ++gamepad) {
        const uint32 bit = 1u << gamepad;
        if ((previousActivePads & bit) != 0 && (writtenPads & bit) == 0) {
            (void)gamepads.SetMotors(gamepad, input::MotorValues{});
        }
    }

    return activePads;
}

// 헤드리스 실행의 고정 프레임 시간이다(결정적 시간 진행).
constexpr double HeadlessFrameSeconds = 1.0 / 60.0;

// 엔진 호스트의 native 타입이다: Sandbox 게임 타입과 HUD 메뉴 화면(Docs/Design/UiToolkit/
// 51-Ut5Completion/51.10-Ug6Design.ko.md UG6a — ui::Screen이 등록된 엔진 호스트 엔진만).
Result<void> RegisterSandboxEngineHostTypes(TypeRegistry& types) noexcept {
    if (auto game = RegisterSandboxTypes(types); !game) {
        return game;
    }

    if (auto panel = RegisterSandboxWorldPanel(types); !panel) {
        return panel;
    }

    return RegisterSandboxMenuScreens(types);
}

// 자체 시험이 띄우는 자식의 프레임 수다.
constexpr uint64 SelfTestFrames = 3;

// 프레임 입력 큐 용량이다(한 프레임에 이보다 많은 이벤트는 버리고 DroppedCount로 센다).
constexpr usize InputQueueCapacity = 256;

// 창 모드의 초당 프레임 상한이다. 공중 항모 데모는 그래픽스 옵션(Frame Rate Limit)이 정한다.
constexpr uint64 NanosecondsPerSecond = 1000000000ull;
constexpr uint32 WindowFramesPerSecond = 60;

// 첫 프레임을 낸 뒤 첫 화면의 준비를 기다리는 상한이다(Docs/Design/SplashScreen 9.4절). 지나면
// 준비되지 않아도 주 창을 보인다.
constexpr uint64 MaxFirstContentWaitSeconds = 10;

// 창 수명 시험의 창 크기다(client 영역 픽셀).
constexpr uint32 TestWindowWidth = 1280;
constexpr uint32 TestWindowHeight = 720;
// `--resize-at-frame`의 시험 크기다(16:9가 아니고 8의 배수가 아닌 비율 결과를 낸다).
constexpr uint32 ResizeTestWidth = 1000;
constexpr uint32 ResizeTestHeight = 600;

// 시작 화면 Shaders 단계다(Docs/Design/SplashScreen 8.3절 PG5 연결). 창 렌더 경로(장치 생성·렌더
// lane 시작)를 이 단계로 보고하고, 엔진 셰이더 준비 진행(EngineShaderHost::SetPreparationProgress —
// Development 공급자가 컴파일할 job 수·끝난 job 수를 보낸다)을 단계 계수에 잇는다. 첫 프레임을 낸
// 뒤(lane 시작 작업이 끝나야 첫 프레임 slot이 나온다) FirstFrame으로 넘어간다. Begin·End는 호스트
// 스레드, 받는 곳은 공급자의 아무 스레드다.
class StartupShaderStep final {
public:
    StartupShaderStep(splash::StartupProgress* startup, render::EngineShaderHost& host) noexcept
        : startup_(startup), host_(host) {
    }

    // 떼기만 한다(단계는 넘기지 않는다 — 시작이 이미 끝났을 수 있다).
    ~StartupShaderStep() noexcept {
        if (active_) {
            host_.SetPreparationProgress({});
        }
    }

    StartupShaderStep(const StartupShaderStep&) = delete;
    StartupShaderStep& operator=(const StartupShaderStep&) = delete;

    void Begin() noexcept {
        if (startup_ == nullptr || active_) {
            return;
        }

        startup_->Enter(splash::StartupStep::Shaders);
        if (auto counter = startup_->MakeStepCounter(0)) {
            counter_ = Move(counter.Value());
        }

        host_.SetPreparationProgress({&Added, &Finished, this});
        active_ = true;
    }

    // 받는 곳을 떼고 준비 진행을 남긴 뒤 FirstFrame으로 넘어간다. Begin하지 않았으면 FirstFrame에만
    // 들어간다. 두 번째부터는 아무 일도 하지 않는다.
    void End() noexcept {
        if (startup_ == nullptr || ended_) {
            return;
        }

        ended_ = true;
        if (active_) {
            host_.SetPreparationProgress({});
            active_ = false;
            Log::Info(LogSandboxHost,
                      "Startup shader preparation reported {Finished} of {Added} shader job(s)",
                      finished_.Load<platform::MemoryOrder::Acquire>(),
                      added_.Load<platform::MemoryOrder::Acquire>());
        }

        startup_->Enter(splash::StartupStep::FirstFrame);
    }

private:
    static void Added(void* context, uint64 jobs) noexcept {
        auto& self = *static_cast<StartupShaderStep*>(context);
        (void)self.added_.FetchAdd<platform::MemoryOrder::AcquireRelease>(jobs);
        self.counter_.AddTotal(jobs);
    }

    static void Finished(void* context, uint64 jobs) noexcept {
        auto& self = *static_cast<StartupShaderStep*>(context);
        (void)self.finished_.FetchAdd<platform::MemoryOrder::AcquireRelease>(jobs);
        self.counter_.Add(jobs);
    }

    splash::StartupProgress* startup_;
    render::EngineShaderHost& host_;
    ProgressCounter counter_;
    platform::Atomic<uint64> added_{0};
    platform::Atomic<uint64> finished_{0};
    bool active_ = false;
    bool ended_ = false;
};

// 호스트 엔진 루프 hook이다(Docs/Design/EngineRuntime 21.5절). 프레임 첫 단계(PumpEvents)에서
// 종료 요청 다리 → 창 펌프 → 게임패드 폴링 → 시험 주입 → 게임 입력 거르기(HUD가 붙었으면 —
// UiToolkit 51.6절 "UG2b 세부") → InputState::BeginFrame 순으로 돈다.
//
// 종료 요청 다리(설계 20절): Ctrl-C·Ctrl-Break·SIGINT·SIGTERM 처리기는 launch::RequestTermination
// 원자 표시만 남긴다. 게임 스레드가 여기서 그 표시를 보고 Engine::RequestExit를 불러 정상 종료로
// 잇는다. 창 닫기 버튼도 같은 길로 끝낸다.
class HostLoopBridge final : public EngineLoopHooks, private AppLifecyclePump::Host {
public:
    struct Options {
        // 시험용: 0이 아니면 이 번째 PumpEvents에서 종료 요청 표시를 남긴다.
        uint64 requestTerminationAtFrame = 0;
        // 시험용: 0이 아닌 값마다 그 번째 PumpEvents에서 큐에 KeyDown(W)를, 다음에 KeyUp(W)를
        // 넣는다.
        uint64 injectKeyAtFrames[2] = {};
        // 시험용: 0이 아니면 이 번째 PumpEvents에서 HUD 첫 플레이어를 GameOnly로 돌린다.
        uint64 hudUiOnlyUntilFrame = 0;
        // 시험용: 0이 아니면 이 번째 PumpEvents에서 창 client 크기를 시험 크기로 바꾼다.
        uint64 resizeAtFrame = 0;
        // 시험용: 장면이 준비된 프레임에서 센 크기 바꾸기와 설정 바꾸기다(EngineHostOptions와
        // 같다).
        uint64 resizeAfterSceneReady = 0;
        Span<const EngineSettingStep> settingSteps;
        // 시험용: 창·게임패드 입력을 pawn에 넘기지 않는다(`--ignore-input` — 사람이 창을 건드려도
        // 카메라가 시작점에 머문다). 시험이 넣는 키(injectKeyAtFrame)는 그대로 넘긴다.
        bool ignoreInput = false;
        // 시험용: 모은 입력 이벤트를 로그로 남긴다.
        bool logInput = false;
        // 창(선택)과 게임패드 backend(선택)다. hook보다 오래 산다.
        platform::Window* window = nullptr;
        platform::GamepadBackend* gamepads = nullptr;
        // 엔진 카메라를 읽을 게임 세션이다(렌더 view). hook보다 오래 산다.
        GameInstanceClient* client = nullptr;
        // 시작 화면(선택)이다. 주 창은 숨긴 채 만들어져 있고, 첫 화면이 준비되면 보이고 한 프레임을
        // 더 그린 뒤 스플래시를 숨긴다(Docs/Design/SplashScreen 9.4절). hook보다 오래 산다.
        splash::SplashScreen* splash = nullptr;
        // 시작 진행(선택)이다. 스플래시를 숨기기 직전에 끝낸다(9.4절 4). hook보다 오래 산다.
        splash::StartupProgress* startup = nullptr;
        // 시작 화면 Shaders 단계(선택)다. 첫 프레임을 낸 뒤 끝낸다(SplashScreen 8.3절). hook보다
        // 오래 산다.
        StartupShaderStep* shaderStep = nullptr;
        // 0이 아니면 이 번째 프레임 끝에서 화면 capture를 요청한다(`--capture` — RS0b4e).
        uint64 captureAtFrame = 0;
        // 소리 녹음 경로와 길이다(`--capture-audio`). null이면 녹음하지 않는다.
        const char* captureAudioPath = nullptr;
        uint64 captureAudioSeconds = 0;
        // 거짓이면 소리를 다 쓴 뒤에도 --frames까지 돈다(영상을 함께 찍는다).
        bool exitAfterAudio = true;
        // 0이 아니면 소리를 장치 없이 프레임마다 1/audioFrameRate초씩 렌더한다(FrameLockedAudio).
        uint32 audioFrameRate = 0;
        // HUD 표시줄 준비 캡처의 K와 상한 프레임이다(`--capture-after-hud-ready` — Docs/Design/
        // UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4c). 0이면 쓰지 않는다. 쓰면
        // captureAtFrame은 0으로 시작하고 준비된 프레임에 정해진다.
        uint64 captureAfterHudReady = 0;
        uint64 hudReadyDeadline = 0;
        // 지형 준비 캡처의 K와 상한 프레임이다(`--capture-after-terrain-ready` —
        // Docs/Design/Terrain 9.7.7절). 0이면 쓰지 않는다. 쓰면 captureAtFrame은 0으로 시작하고
        // 준비된 프레임에 정해진다.
        uint64 captureAfterTerrainReady = 0;
        uint64 terrainReadyDeadline = 0;
        // 장면 준비 캡처의 K와 상한 프레임이다(`--capture-after-scene-ready` — Docs/Design/Renderer
        // 29.9절). 0이면 쓰지 않는다. 쓰면 captureAtFrame은 0으로 시작하고 준비된 프레임에
        // 정해진다.
        uint64 captureAfterSceneReady = 0;
        // 첫 프레임부터 찍는다(장면 준비 캡처의 영상). captureAtFrame은 끝낼 프레임만 정한다.
        bool captureFromStart = false;
        // capture할 때 생성 프레임도 담는다(`--capture-generated`).
        bool captureGenerated = false;
        uint64 sceneReadyDeadline = 0;
        // 장면이 준비된 뒤 스트리밍 셀을 내리거나 다시 올린다(`--streaming-cells`). 그때부터 K를
        // 센다.
        StreamingCellsView streamingCells = StreamingCellsView::None;
        // 장면이 준비된 뒤 텍스처 스트리밍을 움직이는 일과 보고 파일이다.
        TextureStreamingCaptureOptions textureStreaming;
        // 장면이 기다리는 것이 없을 때부터 K를 센다(볼륨 표본을 찍을 때).
        bool waitForSceneLoads = false;
        // 준비 프레임에 대화 견본을 여는지다(SandboxGameHud::OpenConversation).
        bool conversationWhenReady = false;
        // 월드 패널 견본의 컴포넌트다(`--world-panel` — null이면 없음). 맵을 채울 때 정해진다.
        // hook보다 오래 산다. 있으면 준비가 이 패널도 기다린다.
        const ObjectHandle* worldPanel = nullptr;
        // 준비 프레임 R 뒤에 마우스로 패널의 단추를 누르는지다.
        bool pressWorldPanel = false;
        // 준비 프레임 R 기준 패드 주입이다(UG6a 3항 — 앞 padInjectionCount개).
        EnginePadInjection padInjections[MaxEnginePadInjections] = {};
        usize padInjectionCount = 0;
#if SANDBOX_EDITOR_SOURCE
        // 에디터 에셋 소스 호스트(선택 — `--editor-source`, Docs/Design/RocksStrata 39.3절 3)다.
        // PumpEvents 끝에서 Tick한다. 소스 모드가 아니면 null이다. hook보다 오래 산다.
        SandboxEditorSource* editorSource = nullptr;
        // 공급 판정 캡처의 K다(`--capture-after-supply` — MaterialSystem 11.6절 MDS-4). 0이면
        // 쓰지 않는다. 쓰면 captureAtFrame은 0으로 시작하고 가라앉은 프레임에 정해진다.
        uint64 captureAfterSupply = 0;
#endif
    };

    HostLoopBridge(Allocator& allocator, input::InputQueue& queue, const Options& options) noexcept
        : queue_(queue), options_(options), streamingCells_(allocator, options.streamingCells),
          textureStreaming_(options.textureStreaming), toGame_(allocator) {
        if (options_.window != nullptr) {
            platform::SetAppLifecycleWake(&platform::WakeMessageWait);
            // 실패하면 ms 단위로 잔다.
            (void)sleeper_.Initialize();
        }
    }

    ~HostLoopBridge() noexcept {
        if (options_.window != nullptr) {
            platform::SetAppLifecycleWake(nullptr);
        }
    }

    HostLoopBridge(const HostLoopBridge&) = delete;
    HostLoopBridge& operator=(const HostLoopBridge&) = delete;

    // 엔진 LocalPlayer가 읽는 입력 소스다(GameInstance::SetLocalPlayerInput).
    const input::InputState& Input() const noexcept {
        return input_;
    }

    // 창 렌더 경로를 붙인다(Docs/Design/RenderBase 18.5절 1항). screen은 엔진 Shutdown 뒤까지 산다.
    void AttachScreen(screen::ScreenHost* screen) noexcept {
        screen_ = screen;
    }

    // 쿠킹 텍스처 목록을 붙인다(18.5절 7·8항). 프레임 끝에 텍스처 렌더 캐시를 갱신해 준비된
    // 텍스처를 화면에 올리고, 엔진 종료 시작에 handle을 Retire한 뒤 lease를 놓는다(EngineAssets
    // 종료 계약 — AssetSystem 11.8절 6).
    // 게임 월드 렌더 장면 캐시다(종료 hook이 텍스처 캐시보다 먼저 끝낸다 — 텍스처 사용자를 놓는다).
    void AttachSceneCaches(RenderSceneCaches* caches) noexcept {
        sceneCaches_ = caches;
    }

    // 게임 월드 렌더 장면 연결이다. 월드가 사라진 뒤 종료 hook이 lane을 닫기 전에 자원을 놓게 한다.
    // connection은 엔진 Shutdown 뒤까지 산다.
    void AttachSceneConnection(RenderSceneConnection* connection) noexcept {
        sceneConnection_ = connection;
    }

    void AttachTextures(CookedTextureLibrary* textures) noexcept {
        textures_ = textures;
    }

    // 게임 viewport UI 에셋 해석기를 붙인다(UG3c4c). EndFrame이 텍스처 캐시 Update 뒤에 Update하고,
    // 엔진 종료 hook이 장면·텍스처 캐시보다 먼저 Shutdown한다. brushes는 엔진 Shutdown 뒤까지 산다.
    void AttachUiBrushes(ui::UiAssetBrushes* brushes) noexcept {
        brushes_ = brushes;
    }

    // HUD 표시줄 준비 캡처가 계획한 프레임(R + K + 1)에 종료를 요청했는가와 준비된 프레임 R이다.
    bool HudReadyExitRequested() const noexcept {
        return hudReadyExitRequested_;
    }

    // 준비된 프레임에 대화 견본을 열지 못했는가다(실행 실패).
    bool ConversationFailed() const noexcept {
        return conversationFailed_;
    }

    uint64 HudReadyFrame() const noexcept {
        return hudReadyFrame_;
    }

    // 지형 준비 캡처가 계획한 프레임(R + K + 1)에 종료를 요청했는가와 준비된 프레임 R이다.
    bool TerrainReadyExitRequested() const noexcept {
        return terrainReadyExitRequested_;
    }

    uint64 TerrainReadyFrame() const noexcept {
        return terrainReadyFrame_;
    }

    // 고정 프레임 시간 실행(`--fixed-frame-delta`)에서 HUD가 볼 시각(초)이다. 월드처럼 펌프한
    // 프레임 수로만 흐르므로, 기계가 느려도 프레임 번호로 넣는 패드 입력과 대사·화면 전환이
    // 어긋나지 않는다.
    double FixedFrameSeconds() const noexcept {
        return static_cast<double>(pumped_) * HeadlessFrameSeconds;
    }

    // 장면 준비 캡처가 계획한 프레임(R + K + 1)에 종료를 요청했는가와 준비된 프레임 R이다.
    bool SceneReadyExitRequested() const noexcept {
        return sceneReadyExitRequested_;
    }

    // 스트리밍 셀을 움직이지 못했는가다(원인은 Error로 남아 있다).
    bool StreamingCellsFailed() const noexcept {
        return streamingCellsFailed_;
    }

    // 텍스처 스트리밍을 움직이지 못했거나, 찍는 프레임에 가라앉아 있지 않았거나, 보고를 쓰지
    // 못했는가다(원인은 Error로 남아 있다).
    bool TextureStreamingFailed() const noexcept {
        return textureStreamingFailed_;
    }

    // 찍은 프레임의 셀과 벽돌 수다(장면 준비 캡처만). 렌더러의 수는 비어 있다.
    const VolumeLightmapReport& CapturedBricks() const noexcept {
        return volumeLightmap_;
    }

    uint64 SceneReadyFrame() const noexcept {
        return sceneReadyFrame_;
    }

    // 게임 HUD를 붙인다(null이면 뗀다). 붙은 동안 프레임 입력을 HUD viewport의 화면 입력에 먼저
    // 보내고 UI가 받지 않은 것만 게임에 준다(GameInputFilter). hud는 떼기 전까지 산다.
    void AttachGameHud(SandboxGameHud* hud) noexcept {
        hud_ = hud;
        filter_.Reset();
    }

    // 공중 항모 데모의 viewport를 붙인다(null이면 뗀다). 붙은 동안 프레임 입력을 옵션창에 먼저
    // 보내고, 프레임 상한을 그 옵션에서 읽는다. carrier는 떼기 전까지 산다.
    void AttachCarrier(SkyCarrierViewport* carrier) noexcept {
        carrier_ = carrier;
        filter_.Reset();
    }

    // 레벨 검사를 붙인다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.4절).
    // 장면 연결이 열린 뒤 부르고, 그 뒤 EndFrame마다 화면 SubmitFrame 앞에서 부른다. check·
    // connection은 hook보다 오래 산다.
    void AttachLevelCheck(LevelCheck* check, const RenderSceneConnection* connection) noexcept {
        levelCheck_ = check;
        levelCheckConnection_ = connection;
    }

#if SANDBOX_EDITOR_SOURCE
    // 쇼케이스 공급 판정을 붙인다(MDS-4). 장면 연결이 열린 뒤 부르고, 그 뒤 EndFrame마다 화면
    // SubmitFrame 앞에서 판정한다. supply·connection은 hook보다 오래 산다.
    void AttachShowcaseSupply(MaterialShowcaseSupply* supply,
                              const RenderSceneConnection* connection) noexcept {
        supply_ = supply;
        supplyConnection_ = connection;
    }

    // 소스 쇼케이스를 붙인다(Docs/Design/Terrain 14.7.4절). 장면 연결이 열린 뒤 부르고, 그 뒤
    // EndFrame마다 화면 SubmitFrame 앞에서 부른다. showcase·connection은 hook보다 오래 산다.
    void AttachSourceShowcase(SourceShowcase* showcase,
                              const RenderSceneConnection* connection) noexcept {
        sourceShowcase_ = showcase;
        sourceConnection_ = connection;
    }

    // 공급 판정 캡처가 계획한 프레임(S + K + 1)에 종료를 요청했는가다. 거짓이면 상한·창 닫기·종료
    // 요청으로 그 전에 끝났다.
    bool SupplyExitRequested() const noexcept {
        return supplyExitRequested_;
    }

    // 공급이 가라앉은 프레임(S)과 그때 정한 capture 프레임(S + K)이다. 가라앉지 않았으면 0이다.
    uint64 SupplySettledFrame() const noexcept {
        return supply_ != nullptr ? supply_->SettledFrame() : 0;
    }

    uint64 SupplyCaptureFrame() const noexcept {
        return supplyExitFrame_ != 0 ? supplyExitFrame_ - 1 : 0;
    }

    // 지금까지 돈 프레임 수(PumpEvents 횟수)다.
    uint64 PumpedFrames() const noexcept {
        return pumped_;
    }

#endif
    // 소리 녹음을 파일까지 마쳤는가다.
    bool AudioCaptured() const noexcept {
        return audioCapture_ == AudioCaptureState::Written;
    }

    // Shaders 단계를 hook 밖에서 닫았다(렌더 경로가 열리지 않음 — 첫 프레임을 기다리지 않는다).
    void ForgetShaderStep() noexcept {
        options_.shaderStep = nullptr;
    }

    // 렌더 lane slot 대기 중 창 메시지 펌프다(5.3절 — 펌프한 이벤트는 다음 PumpEvents가 모은다).
    render::RenderLanePump LanePump() noexcept {
        return {&PumpLaneWindow, this};
    }

    void PumpEvents(Engine& engine) noexcept override {
        ++pumped_;
        UpdateAudioCapture(engine);
        if (options_.requestTerminationAtFrame != 0 &&
            pumped_ == options_.requestTerminationAtFrame) {
            launch::RequestTermination();
        }

        if (launch::IsTerminationRequested()) {
            engine.RequestExit();
        }

        ApplySettingSteps(engine);
        if (options_.window != nullptr) {
            const bool resizesAfterReady =
                options_.resizeAfterSceneReady != 0 && sceneReadyFrame_ != 0 &&
                pumped_ == sceneReadyFrame_ + options_.resizeAfterSceneReady;
            if (resizesAfterReady ||
                (options_.resizeAtFrame != 0 && pumped_ == options_.resizeAtFrame)) {
                if (auto resized =
                        options_.window->SetClientSize(ResizeTestWidth, ResizeTestHeight);
                    !resized) {
                    Log::Error(LogSandboxHost, "The test window resize failed: {Error}",
                               ErrorCodeName(resized.Error()));
                    engine.RequestExit();
                }
            }

            if (screen_ != nullptr) {
                screen_->BeginInput(LanePump());
            }

            pumping_ = &engine;
            lifecycle_.Dispatch(engine);
            PumpWindow();
            // 앱이 뒤로 갔으면 돌아오거나 끝날 때까지 여기서 기다린다(AudioSystem 3.62.5절).
            lifecycle_.WaitWhileInBackground(engine, *this);
            pumping_ = nullptr;
            // 창 포커스가 비활성 창 볼륨(audio.unfocused.volume)을 정한다(3.35.9절).
            if (auto* audio = engine.GetSubsystem<AudioEngineSubsystem>()) {
                audio->SetApplicationForeground(options_.window->HasFocus());
            }

            if (launch::IsTerminationRequested()) {
                engine.RequestExit();
            }

            const bool rendering = screen_ != nullptr && screen_->IsRunning();
            // 크기 변경은 렌더 lane의 표면 작업이다(새 surface면 스왑체인을 다시 만든다). 렌더가
            // 없으면 빈 프레임을 낸다(Android는 첫 프레임 전까지 입력을 보내지 않는다).
            uint32 width = 0;
            uint32 height = 0;
            if (options_.window->ConsumeResize(width, height)) {
                if (rendering) {
                    screen_->RecreateSurface(*options_.window);
                    screen_->Resize(width, height);
                } else {
                    options_.window->PresentBlankFrame();
                }
            }

            if (options_.window->IsCloseRequested()) {
                options_.window->ClearCloseRequest();
                Log::Info(LogSandboxHost, "Window close requested");
                engine.RequestExit();
            }
        }

        if (options_.gamepads != nullptr) {
            options_.gamepads->Poll(queue_);
        }

        // input.use_mouse_for_touch(설정 문맥이 묶인 게임 스레드 —
        // Docs/Design/TouchInput.ko.md 3.4절).
        input_.SetMouseTouchEmulation(input::UseMouseForTouchSetting());

        if (options_.ignoreInput) {
            queue_.Clear();
        }

        for (const uint64 frame : options_.injectKeyAtFrames) {
            if (frame != 0 && pumped_ == frame) {
                (void)queue_.Push(input::InputEvent::KeyDown(input::Key::W));
            } else if (frame != 0 && pumped_ == frame + 1) {
                (void)queue_.Push(input::InputEvent::KeyUp(input::Key::W));
            }
        }

        InjectPadButtons();
        InjectWorldPanelPress();

        // 이번 프레임 이벤트를 모으는 동안 큐가 버렸으면 손실 복구를
        // 한다(Docs/Design/TouchInput.ko.md 3.3절).
        const uint64 dropped = queue_.DroppedCount();
        bool filterLost = false;
        if (dropped != droppedSeen_) {
            filter_.NoteEventsLost();
        }

        if (options_.logInput) {
            inputLog_.Write(queue_.Events());
        }

        ShareGameScreen();
        const Span<const input::InputEvent> gameEvents =
            FilterGameInput(queue_.Events(), filterLost);
        input_.BeginFrame(gameEvents, dropped != droppedSeen_ || filterLost);
        droppedSeen_ = dropped;
        queue_.Clear();
#if SANDBOX_EDITOR_SOURCE
        // 소스 준비를 거둔다(39.3절 3 — Engine 하위 시스템 단계보다 앞이라 이번 프레임에 끝난
        // 준비를 같은 프레임에 쓴다).
        if (options_.editorSource != nullptr) {
            options_.editorSource->Tick();
        }
#endif
    }

    // 창 모드면 프레임 간격을 상한에 맞춘다(FrameLimit). 누적 deadline을 두고 deadline 전이면 남은
    // 만큼 잔다(늦게 깬 만큼 다음 프레임이 덜 자서 평균이 맞는다). 한 간격 넘게 밀리면 deadline을
    // 지금으로 다시 잡는다(밀린 프레임을 몰아 돌리지 않는다). 헤드리스와 상한이 없는 실행은
    // 기다리지 않는다.
    void EndFrame(Engine& engine) noexcept override {
        if (options_.gamepads != nullptr && options_.client != nullptr) {
            activeMotorPads_ =
                WriteLocalPlayerMotors(*options_.client, *options_.gamepads, activeMotorPads_);
        }

#if SANDBOX_EDITOR_SOURCE
        UpdateShowcaseSupply(engine);
#endif
        RenderFrameAudio(engine);
        if (screen_ != nullptr) {
            if (textures_ != nullptr) {
                // 실패는 streamer가 로그에 적는다. 콘솔에서 바꾼 값은 다음 프레임부터 듣는다.
                (void)textures_->Cache().Streamer().ApplySettings(
                    render::TextureStreamingSettingsFromCVars());
                const uint64 started = platform::MonotonicNanoseconds();
                textures_->Update(sceneConnection_ != nullptr
                                      ? sceneConnection_->TextureViewpoints()
                                      : Span<const streaming::StreamingViewpoint>());
                textureUpdateNanoseconds_ = platform::MonotonicNanoseconds() - started;
            }

            if (brushes_ != nullptr) {
                brushesLoading_ = brushes_->Update();
            }

            if (hud_ != nullptr) {
                hud_->Update();
            }

            if (carrier_ != nullptr) {
                carrier_->Update();
                if (const SkyCarrierGraphicsCheck* const check = carrier_->GraphicsCheck();
                    check != nullptr && check->IsFinished()) {
                    engine.RequestExit();
                }
            }

            UpdateHudReadyCapture(engine);
            UpdateTerrainReadyCapture(engine);
            UpdateSceneReadyCapture(engine);
            RequestListedTextures();
            screen_->HandleInspectorInput(input_);
            const bool capturesNow =
                options_.captureFromStart
                    ? pumped_ == 1
                    : options_.captureAtFrame != 0 && pumped_ == options_.captureAtFrame;
            if (capturesNow) {
                CountCapturedBricks();
                if (auto requested = screen_->RequestCapture(); !requested) {
                    Log::Error(LogSandboxHost, "The screen capture could not be requested: {Error}",
                               ErrorCodeName(requested.Error()));
                } else if (options_.captureGenerated) {
                    if (auto generated = screen_->RequestGeneratedCapture(); !generated) {
                        Log::Error(LogSandboxHost,
                                   "The generated frame capture could not be requested: {Error}",
                                   ErrorCodeName(generated.Error()));
                    }
                }
            }

#if SANDBOX_EDITOR_SOURCE
            UpdateSourceShowcase(engine);
#endif
            UpdateLevelCheck(engine);
            screen_->SubmitFrame(options_.client);
        }

        // 첫 프레임을 냈다(lane 시작 작업 — 엔진 셰이더 준비 — 이 끝나야 첫 프레임 slot이 나온다).
        if (options_.shaderStep != nullptr) {
            options_.shaderStep->End();
            options_.shaderStep = nullptr;
        }

        HandOffFromSplash();
        if (options_.window == nullptr) {
            return;
        }

        const uint32 limit = FrameLimit();
        if (limit == 0) {
            deadline_ = 0;
            return;
        }

        const uint64 interval = NanosecondsPerSecond / limit;
        const uint64 now = platform::MonotonicNanoseconds();
        if (deadline_ == 0 || now > deadline_ + interval) {
            deadline_ = now;
        }

        deadline_ += interval;
        if (now < deadline_) {
            sleeper_.SleepNanoseconds(deadline_ - now);
        }
    }

    // 초당 프레임의 상한이다(0이면 없음).
    uint32 FrameLimit() const noexcept {
        const SkyCarrierGraphics* const graphics =
            carrier_ != nullptr ? carrier_->Graphics() : nullptr;
        return graphics != nullptr ? graphics->FrameLimit() : WindowFramesPerSecond;
    }

    // 첫 화면을 더 기다리지 않는지다(Docs/Design/SplashScreen 9.4절): 컴포넌트·장면·UI가 읽는 것이
    // 없는 프레임이 이어졌고 그 첫 프레임을 GPU가 마쳤다(슬롯을 다시 쓰는 프레임은 그 슬롯의 앞
    // 프레임이 끝난 뒤에 나온다). 상한이 지나면 Warning을 한 번 남기고 참이다. SubmitFrame 뒤에
    // 프레임마다 한 번 부른다.
    bool IsFirstScreenReady() noexcept {
        if (screen_ == nullptr || firstScreenDone_) {
            return true;
        }

        const bool assets = options_.client == nullptr || ComponentAssetsReady();
        const bool scene = screen_->LoadFreeFrames() != 0;
        const FirstScreenGate::State state = firstScreen_.Update(
            assets && scene && !brushesLoading_, platform::MonotonicNanoseconds());
        firstScreenDone_ = state != FirstScreenGate::State::Waiting;
        if (state == FirstScreenGate::State::TimedOut) {
            Log::Warning(LogSandboxHost,
                         "The window is shown before its first screen is ready: waited {Seconds} s "
                         "(component assets ready {Assets}, scene ready {Scene}, UI assets loading "
                         "{Loading})",
                         MaxFirstContentWaitSeconds, assets, scene, brushesLoading_);
        }

        return firstScreenDone_;
    }

    // 스플래시에서 주 창으로 넘긴다(Docs/Design/SplashScreen 9.4절): 첫 화면이 준비된 뒤 숨겨 둔 주
    // 창을 보이고 앞으로 가져오고, 보인 뒤 한 프레임을 더 낸 다음 스플래시를 숨긴다(숨긴 창에 낸
    // 프레임이 보이는 순간 화면에 남는다는 보장이 없어서다). 최소 표시 시간(9.7절)이 지날 때까지는
    // 주 창을 숨긴 채 엔진 프레임을 계속 돈다.
    void HandOffFromSplash() noexcept {
        if (options_.splash == nullptr) {
            return;
        }

        if (!IsFirstScreenReady()) {
            return;
        }

        // 첫 화면이 준비됐다 — 시작 일은 여기까지다(그 뒤 최소 표시 대기는 단계 시간에 넣지 않는다,
        // Docs/Design/SplashScreen 8.2절).
        if (options_.startup != nullptr) {
            options_.startup->MarkReady();
        }

        if (windowShown_) {
            if (options_.startup != nullptr) {
                options_.startup->Finish();
                options_.startup = nullptr;
            }

            options_.splash->Hide();
            options_.splash = nullptr;
        } else if (options_.splash->CanHide()) {
            if (options_.window != nullptr) {
                options_.window->ShowAndActivate();
            }

            windowShown_ = true;
        }
    }

    // 엔진 종료 hook을 렌더 lane 종료 단계에 잇는다(Docs/Design/RenderBase 5.5절).
    void BeginShutdown(Engine&) noexcept override {
        // 낸 프레임이 끝난 뒤에 캐시를 놓는다. packet의 메시 추가는 캐시가 쥔 section 목록을
        // 가리킨다. 이 대기는 lane이 오래 멈춰 있어도 끝까지 기다린다. 실패는 lane 실패(장치 손실
        // 등)이고 그때도 낸 프레임은 끝나 있다.
        if (screen_ != nullptr) {
            if (auto finished = screen_->FinishFrames(); !finished) {
                Log::Error(LogSandboxHost,
                           "The render lane had failed before its last frames ended ({Error})",
                           ErrorCodeName(finished.Error()));
            }
        }

        // UI 해석기가 먼저 놓는다(머티리얼이 잡은 텍스처 → 캐시 Release — UiAssetBrushes 수명).
        if (brushes_ != nullptr) {
            brushes_->Shutdown();
        }

        if (sceneCaches_ != nullptr) {
            sceneCaches_->Shutdown();
        }

        if (textures_ != nullptr) {
            textures_->Release();
        }
    }

    Result<void> CompleteInFlightWork(Engine&) noexcept override {
        auto idle = screen_ != nullptr ? screen_->WaitFramesIdle() : Result<void>::Success();
        if (sceneConnection_ != nullptr) {
            sceneConnection_->Shutdown();
        }

        return idle;
    }

    Result<uint64> DrainShutdownCleanup(Engine&) noexcept override {
        return screen_ != nullptr ? screen_->DrainRetires() : Result<uint64>::Success(0);
    }

    Result<void> VerifyShutdownClosure(Engine&) noexcept override {
        return screen_ != nullptr ? screen_->CloseResources() : Result<void>::Success();
    }

    Result<void> StopExecutors(Engine&) noexcept override {
        return screen_ != nullptr ? screen_->Stop() : Result<void>::Success();
    }

private:
    // 준비 프레임 R 기준 패드 주입을 큐에 넣는다(UG6a 3항): R+frame에 누른 snapshot, 다음 프레임에
    // 놓은 snapshot(패드 0, 연결됨). 준비 전이면 아무것도 하지 않는다.
    void InjectPadButtons() noexcept {
        if (hudReadyFrame_ == 0) {
            return;
        }

        for (usize index = 0; index < options_.padInjectionCount; ++index) {
            const EnginePadInjection& injection = options_.padInjections[index];
            const uint64 at = hudReadyFrame_ + injection.frame;
            if (pumped_ != at && pumped_ != at + 1) {
                continue;
            }

            input::GamepadSnapshot snapshot;
            snapshot.connected = true;
            snapshot.buttons =
                pumped_ == at ? 1u << static_cast<uint32>(injection.button) : uint32{0};
            if (auto pushed = queue_.Push(input::InputEvent::Gamepad(0, snapshot)); !pushed) {
                Log::Error(LogSandboxHost,
                           "The test gamepad input could not be queued at frame "
                           "{Frame}",
                           pumped_);
            }
        }
    }

    // 준비 프레임 R 뒤에 패널의 단추를 누른다: R+1에 커서를 옮기고 R+2에 누르고 R+3에 놓는다. 창
    // 입력과 같은 큐로 들어가 같은 길을 지난다.
    void InjectWorldPanelPress() noexcept {
        if (!options_.pressWorldPanel || hudReadyFrame_ == 0 || pumped_ <= hudReadyFrame_) {
            return;
        }

        const Vec2 at = worldPanel_.button;
        const uint64 step = pumped_ - hudReadyFrame_;
        const input::InputEvent events[] = {
            input::InputEvent::MouseMove(at.x, at.y),
            input::InputEvent::MouseDown(input::MouseButton::Left, at.x, at.y),
            input::InputEvent::MouseUp(input::MouseButton::Left, at.x, at.y)};
        if (step > sizeof(events) / sizeof(events[0])) {
            return;
        }

        if (auto pushed = queue_.Push(events[step - 1]); !pushed) {
            Log::Error(LogSandboxHost, "The test mouse input could not be queued at frame {Frame}",
                       pumped_);
        }
    }

    // 월드 패널이 없거나 장면에 보일 준비가 끝났는지다. 끝났으면 worldPanel_에 자리를 적는다.
    bool IsWorldPanelReady() noexcept {
        if (options_.worldPanel == nullptr) {
            return true;
        }

        bool ready = false;
        if (options_.client != nullptr) {
            (void)options_.client->WithInstance([&](GameInstance& instance) noexcept {
                World* const world = instance.CurrentWorld();
                ready = world != nullptr &&
                        ReadSandboxWorldPanel(*world, *options_.worldPanel, worldPanel_);
                return true;
            });
        }

        return ready;
    }

    // HUD 표시줄 준비를 판정한다(UG3c4c 명시 gate). 처음 준비된 프레임 R에 Info를 쓰고 capture
    // 프레임을 R + K, 종료 프레임을 R + K + 1로 정한다. 준비는 entry 수가 기대 수이고, CVar
    // `ui.input.show_keys`가 참이면 모든 아이콘이 보이고 해석기가 읽는 키가 없으며 한 번 이상
    // 상태를 바꿨을 때, 거짓이면 보이는 아이콘이 없고 아이콘 자료 로드가 끝났을 때다(로드 전
    // NotReady로 접힌 것과 구분). 어느 쪽이든 읽는 글꼴 에셋이 없어야 한다. 상한 프레임까지
    // 준비되지 않으면 Error다.
    void UpdateHudReadyCapture(Engine& engine) noexcept {
        if (options_.captureAfterHudReady == 0 || hudReadyExitRequested_) {
            return;
        }

        if (hudReadyFrame_ == 0 && hud_ != nullptr) {
            auto state = hud_->ActionBarState();
            const bool shown = state && state.Value().entries == state.Value().expected &&
                               state.Value().iconsShown == state.Value().entries &&
                               brushes_ != nullptr && !brushesLoading_ && brushes_->Revision() != 0;
            const bool hidden = state && state.Value().entries == state.Value().expected &&
                                state.Value().iconsShown == 0 && state.Value().pendingIconSets == 0;
            const bool panel = IsWorldPanelReady();
            const bool text = !screen_->IsLoadingFonts();
            if (state && (state.Value().showKeys ? shown : hidden) && panel && text) {
                hudReadyFrame_ = pumped_;
                options_.captureAtFrame = pumped_ + options_.captureAfterHudReady;
                hudReadyExitFrame_ = options_.captureAtFrame + 1;
                Log::Info(
                    LogSandboxHost,
                    "The HUD action bar is ready at frame {Frame}: {Entries} entries, {Icons} "
                    "icons shown",
                    pumped_, state.Value().entries, state.Value().iconsShown);
                if (options_.worldPanel != nullptr) {
                    Log::Info(LogSandboxHost,
                              "The world panel is ready: button at {ButtonX} {ButtonY}, lamp at "
                              "{LampX} {LampY}",
                              static_cast<uint32>(worldPanel_.button.x),
                              static_cast<uint32>(worldPanel_.button.y),
                              static_cast<uint32>(worldPanel_.lamp.x),
                              static_cast<uint32>(worldPanel_.lamp.y));
                }

                if (options_.conversationWhenReady && !hud_->OpenConversation()) {
                    // 원인은 OpenConversation이 Error로 남긴다. 견본 없는 화면을 찍지 않고 끝낸다.
                    conversationFailed_ = true;
                    hudReadyExitRequested_ = true;
                    engine.RequestExit();
                    return;
                }
            } else if (pumped_ == options_.hudReadyDeadline && !hudReadyWarned_) {
                hudReadyWarned_ = true;
                Log::Error(LogSandboxHost,
                           "The HUD action bar was not ready by frame {Frame} ({Entries} entries, "
                           "{Icons} icons shown, show keys {Show}, resolver loading {Loading}, "
                           "world panel ready {Panel}, fonts ready {Fonts})",
                           pumped_, state ? state.Value().entries : 0,
                           state ? state.Value().iconsShown : 0,
                           state ? state.Value().showKeys : false, brushesLoading_, panel, text);
            }
        }

        if (hudReadyExitFrame_ != 0 && pumped_ == hudReadyExitFrame_) {
            hudReadyExitRequested_ = true;
            engine.RequestExit();
        }
    }

    // 지금 World의 컴포넌트가 기다리는 에셋이 없고 지형의 Polyte 묶음이 모두 정해졌는지다. World가
    // 없으면(맵 여는 중) 거짓이다.
    bool ComponentAssetsReady() noexcept {
        bool ready = false;
        (void)options_.client->WithInstance([&ready](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            if (world == nullptr) {
                return;
            }

            const auto* loader = world->GetSubsystem<ComponentAssetLoader>();
            ready = loader == nullptr || loader->Stats().pending == 0;
            if (const auto* terrains = world->GetSubsystem<TerrainWorldSubsystem>()) {
                const TerrainPolyteGroupCounts groups = terrains->Polyte().Counts(*world);
                ready = ready && groups.Of(TerrainPolyteGroupState::Checking) == 0 &&
                        groups.Of(TerrainPolyteGroupState::Loading) == 0;
            }
        });
        return ready;
    }

    // 레벨의 지형이 다 그려졌는지 판정한다(Terrain 9.7.7절). 컴포넌트 에셋이 다 온 뒤에 넘긴
    // 프레임이 기다리는 것 없이 지형을 그렸으면 준비된 프레임 R이다. capture 프레임을 R + K, 종료
    // 프레임을 R + K + 1로 정한다. 상한 프레임까지 준비되지 않으면 Error다.
    void UpdateTerrainReadyCapture(Engine& engine) noexcept {
        if (options_.captureAfterTerrainReady == 0 || terrainReadyExitRequested_) {
            return;
        }

        if (terrainReadyFrame_ == 0) {
            if (!terrainAssetsReady_ && ComponentAssetsReady()) {
                terrainAssetsReady_ = true;
                terrainReadyAfter_ = screen_->FramesSubmitted();
            }

            if (terrainAssetsReady_ && screen_->LastDrawnTerrainFrame() > terrainReadyAfter_) {
                terrainReadyFrame_ = pumped_;
                options_.captureAtFrame = pumped_ + options_.captureAfterTerrainReady;
                terrainReadyExitFrame_ = options_.captureAtFrame + 1;
                Log::Info(LogSandboxHost, "The terrain is drawn completely at frame {Frame}",
                          pumped_);
            } else if (pumped_ == options_.terrainReadyDeadline) {
                Log::Error(LogSandboxHost,
                           "The terrain was not drawn completely by frame {Frame} (component "
                           "assets ready {Assets}, last frame with complete terrain {Drawn})",
                           pumped_, terrainAssetsReady_, screen_->LastDrawnTerrainFrame());
            }
        }

        if (terrainReadyExitFrame_ != 0 && pumped_ == terrainReadyExitFrame_) {
            terrainReadyExitRequested_ = true;
            engine.RequestExit();
        }
    }

    // 장면이 준비된 뒤 정한 프레임에 설정을 바꾼다(`--set-after-scene-ready`).
    void ApplySettingSteps(Engine& engine) noexcept {
        for (const EngineSettingStep& step : options_.settingSteps) {
            if (sceneReadyFrame_ == 0 || pumped_ != sceneReadyFrame_ + step.frame) {
                continue;
            }

            config::ConfigContext* const settings = engine.Settings();
            auto changed = settings != nullptr
                               ? settings->AddAssignment(config::ConfigLayer::Console,
                                                         "scene-ready-step", step.name, step.value)
                               : Result<void>::Failure(ErrorCode::NotReady);
            if (!changed) {
                Log::Error(LogSandboxHost, "The test could not set {Name} to {Value}: {Error}",
                           step.name, step.value, ErrorCodeName(changed.Error()));
            }
        }
    }

    // 장면 내용이 준비됐는지 본다(명시 gate — Docs/Design/Renderer 29.9절). 준비될 때까지 World
    // 시간을 멈춘다. 지난 프레임이 내용을 처음 그렸으면 그 프레임이 R이고 capture를 R + K, 종료를 R
    // + K + 1로 정한다(스트리밍 셀을 움직이면 그 뒤부터 센다). SubmitFrame 앞에서 부르므로 준비는
    // 한 프레임 뒤에 안다(K ≥ 1). 상한까지 준비되지 않으면 Error다.
    void UpdateSceneReadyCapture(Engine& engine) noexcept {
        if (options_.captureAfterSceneReady == 0 || sceneReadyExitRequested_) {
            return;
        }

        if (sceneReadyFrame_ == 0) {
            const bool ready = screen_->ContentFrames() != 0;
            for (usize index = 0; index < engine.WorldCount(); ++index) {
                engine.WorldAt(index)->SetDebugPaused(!ready);
            }

            if (ready) {
                sceneReadyFrame_ = pumped_ - 1;
                Log::Info(LogSandboxHost, "The scene content is ready at frame {Frame}",
                          sceneReadyFrame_);
            } else if (pumped_ == options_.sceneReadyDeadline) {
                Log::Error(LogSandboxHost, "The scene content was not ready by frame {Frame}",
                           pumped_);
            }
        }

        if (sceneReadyFrame_ != 0 && options_.captureAtFrame == 0) {
            ScheduleSceneCapture(engine);
        }

        if (options_.captureAtFrame != 0) {
            CheckTextureStreaming();
        }

        if (options_.captureAtFrame != 0 && pumped_ == options_.captureAtFrame + 1) {
            sceneReadyExitRequested_ = true;
            engine.RequestExit();
        }
    }

    // 텍스처 표시 목록을 처음 넘길 때 쿠킹 텍스처를 모두 요청한다. 표시 목록은 모든 mip을 보여
    // 주므로 요청한 텍스처는 종료까지 전체가 상주한다. 시작할 때 요청하면 장면의 텍스처가
    // 스트리밍하지 않는다.
    void RequestListedTextures() noexcept {
        if (textures_ == nullptr || listedTexturesRequested_ ||
            !screen::ScreenHost::IsInspectorStep(input_)) {
            return;
        }

        listedTexturesRequested_ = true;
        Log::Info(LogSandboxHost, "The texture inspector keeps every cooked texture fully resident "
                                  "until exit; scene textures no longer stream");
        if (auto requested = textures_->RequestAll(); !requested) {
            Log::Error(LogSandboxHost, "The cooked textures could not be listed: {Error}",
                       ErrorCodeName(requested.Error()));
        }
    }

    // 찍기 직전과 직후에 텍스처 스트리밍이 가라앉아 있는지 보고, 찍은 뒤 mip 수를 파일로 쓴다.
    // 준비를 판단한 뒤에 새로 올라오기 시작한 것이 있으면 그림이 실행마다 다를 수 있다. 보고를 쓰는
    // 실행은 실패다. 그 밖의 실행은 움직이는 장면을 찍은 것일 수 있으므로 Warning만 남긴다.
    void CheckTextureStreaming() noexcept {
        const bool before = pumped_ == options_.captureAtFrame;
        const bool after = pumped_ == options_.captureAtFrame + 1;
        if (!before && !after) {
            return;
        }

        TextureRenderCache* textures = screen_->TextureCache();
        const bool settled = textures != nullptr && textures->Streamer().IsSettled();
        if (!textureStreaming_.HasReport()) {
            if (textures != nullptr && !settled) {
                Log::Warning(LogSandboxHost,
                             "Texture streaming was still moving at capture frame {Frame}: the "
                             "image may differ between runs",
                             options_.captureAtFrame);
            }

            return;
        }

        if (!settled) {
            Log::Error(LogSandboxHost,
                       "Texture streaming was still moving at capture frame {Frame}",
                       options_.captureAtFrame);
            textureStreamingFailed_ = true;
        }

        if (after && textures != nullptr && !textureStreaming_.WriteReport(*textures)) {
            textureStreamingFailed_ = true;
        }
    }

    // 스트리밍 셀이 찍을 상태에 이르렀으면(건드리지 않으면 바로) 지난 프레임에서 K를 세어 capture
    // 프레임을 정한다. 셀을 움직이지 못하면 찍지 않고 끝낸다. 원인은 streamingCells_가 Error로
    // 남긴다.
    void ScheduleSceneCapture(Engine& engine) noexcept {
        if (streamingCellsFailed_ || textureStreamingFailed_) {
            return;
        }

        if (textureStreaming_.HasWork()) {
            TextureRenderCache* textures = screen_->TextureCache();
            const bool canMove = textures != nullptr && engine.Settings() != nullptr;
            auto moved =
                canMove ? textureStreaming_.Update(*engine.Settings(), *textures, screen_->Device(),
                                                   textureUpdateNanoseconds_)
                        : Result<bool>::Failure(ErrorCode::NotReady);
            if (!moved) {
                Log::Error(LogSandboxHost, "The texture streaming run failed: {Error}",
                           ErrorCodeName(moved.Error()));
                textureStreamingFailed_ = true;
                engine.RequestExit();
                return;
            }

            // 되돌아온 화면은 장면 시계를 처음부터 다시 센다. 다른 실행과 같은 프레임 번호에서
            // 찍는다.
            const bool isDone = moved.Value();
            if (isDone && !textureStreamingDone_) {
                textureStreamingDone_ = true;
                // 다시 센 시계로 왕복을 또 하지 않는다.
                if (options_.textureStreaming.sweeps) {
                    screen_->SetCameraPath(screen::ScreenCameraPath::None);
                }

                screen_->RestartSceneClock();
            }

            if (!isDone || screen_->ContentFrames() == 0) {
                if (pumped_ == options_.sceneReadyDeadline) {
                    Log::Error(LogSandboxHost, "Frame {Frame} came while still waiting for {Step}",
                               pumped_,
                               isDone ? StringView("the scene to be drawn again")
                                      : StringView(textureStreaming_.StepName()));
                }

                return;
            }
        }

        bool isLoading = false;
        if (options_.streamingCells != StreamingCellsView::None || options_.waitForSceneLoads) {
            (void)options_.client->WithInstance([&](GameInstance& instance) noexcept {
                World* world = instance.CurrentWorld();
                isLoading = world == nullptr || screen_->IsSceneLoading(*world);
            });
        }

        auto reached = streamingCells_.Update(*options_.client, isLoading);
        if (!reached) {
            streamingCellsFailed_ = true;
            engine.RequestExit();
            return;
        }

        if (!reached.Value()) {
            if (pumped_ == options_.sceneReadyDeadline) {
                streamingCells_.ReportUnfinished();
            }

            return;
        }

        if (options_.waitForSceneLoads) {
            // 올린 것을 장면에 전하기 전에는 기다리는 것이 0으로 보인다. 그래서 두 번 이어서 본다.
            constexpr uint32 SettledFrameCount = 2;
            settledFrames_ = isLoading ? 0 : settledFrames_ + 1;
            if (settledFrames_ < SettledFrameCount) {
                if (pumped_ == options_.sceneReadyDeadline) {
                    Log::Error(LogSandboxHost,
                               "The scene was still loading its lighting at frame {Frame}",
                               pumped_);
                }

                return;
            }
        }

        options_.captureAtFrame = pumped_ - 1 + options_.captureAfterSceneReady;
    }

    // 찍는 프레임의 셀과 벽돌을 센다(장면 준비 캡처만).
    void CountCapturedBricks() noexcept {
        if (options_.captureAfterSceneReady == 0 || options_.client == nullptr) {
            return;
        }

        (void)options_.client->WithInstance([&](GameInstance& instance) noexcept {
            World* const world = instance.CurrentWorld();
            if (world == nullptr) {
                return;
            }

            if (auto counted = CountStreamedBricks(*world, volumeLightmap_); !counted) {
                Log::Error(LogSandboxHost, "The volume lightmap could not be counted: {Error}",
                           ErrorCodeName(counted.Error()));
            }
        });
    }

    // 창의 크기와 커서를 게임에 넣는다(Docs/Design/EngineRuntime 20.5절). 메뉴가 입력을 가져가도
    // 맞도록 거르기 전에 부른다. 최소화해 크기가 0이면 앞 크기를 둔다.
    void ShareGameScreen() noexcept {
        if (options_.window == nullptr || options_.client == nullptr) {
            return;
        }

        const IntVec2 size(static_cast<int32>(options_.window->Width()),
                           static_cast<int32>(options_.window->Height()));
        gameScreen_.size = size.x > 0 && size.y > 0 ? size : gameScreen_.size;
        gameScreen_.TrackMouse(queue_.Events());
        (void)options_.client->WithInstance(
            [this](GameInstance& instance) noexcept { (void)instance.SetGameScreen(gameScreen_); });
    }

    // HUD가 붙었으면 창 focus를 viewport에 알리고 프레임 입력을 화면 입력에 먼저 보낸 뒤 게임에 줄
    // 사건을 돌려준다(51.6절 "UG2b 세부" — 순서: --ignore-input 비우기 → 시험 주입 → 창 focus
    // 알림 → 거르기). 붙지 않았으면 그대로다. 거르기가 실패하면 그 프레임 사건을 버리고 lost를
    // 켠다 — 호출자가 손실 복구로 눌린 것을 모두 놓고, 누름 주인 기록도 비운다.
    Span<const input::InputEvent> FilterGameInput(Span<const input::InputEvent> events,
                                                  bool& lost) noexcept {
        GameViewportUi* viewport = hud_ != nullptr ? hud_->Viewport() : nullptr;
        if (carrier_ != nullptr) {
            carrier_->HandleKeys(events);
            viewport = &carrier_->Viewport();
        }

        if (viewport == nullptr || options_.client == nullptr) {
            return events;
        }

        // Sandbox는 viewport가 곧 창이라 되찾음 capture를 허락한다(UE OnFocusReceived).
        // --ignore-input 실행은 창 focus를 알리지 않는다 — 시험이 영구 capture로 사람의 커서를
        // 가두지 않게(키 라우팅은 창 focus와 상관없다).
        if (options_.window != nullptr) {
            const bool focused = !options_.ignoreInput && options_.window->HasFocus();
            if (focused != viewportFocused_) {
                viewport->SetWindowFocused(focused, true);
                viewportFocused_ = focused;
            }
        }

        if (hud_ != nullptr && options_.hudUiOnlyUntilFrame != 0 &&
            pumped_ == options_.hudUiOnlyUntilFrame) {
            if (auto game = hud_->SetUiOnlyInput(false); !game) {
                Log::Error(LogSandboxHost, "The HUD player could not return to GameOnly: {Error}",
                           ErrorCodeName(game.Error()));
            }
        }

        toGame_.Clear();
        if (auto filtered = filter_.Filter(*options_.client, *viewport, events, toGame_);
            !filtered) {
            // 거르지 않고 주면 UI가 막아야 할 입력(메뉴 중 이동)이 게임에 간다.
            Log::Warning(LogSandboxHost,
                         "The game input filter failed: {Error}; this frame's input is dropped "
                         "and held keys are released",
                         ErrorCodeName(filtered.Error()));
            filter_.Reset();
            lost = true;
            return {};
        }

        return Span<const input::InputEvent>(toGame_.Data(), toGame_.Size());
    }

    enum class AudioCaptureState : uint8 {
        Waiting,
        Recording,
        Written,
        Failed
    };

    // 녹음을 시작하고, 파일을 다 쓴 프레임에 Engine 종료를 요청한다(영상을 함께 찍지 않을 때).
    void UpdateAudioCapture(Engine& engine) noexcept {
        if (options_.captureAudioPath == nullptr) {
            return;
        }

        auto* audio = engine.GetSubsystem<AudioEngineSubsystem>();
        if (audioCapture_ == AudioCaptureState::Waiting) {
            auto started =
                audio != nullptr
                    ? audio->StartOutputCapture(static_cast<float>(options_.captureAudioSeconds),
                                                StringView(options_.captureAudioPath))
                    : Result<void>::Failure(ErrorCode::NotFound);
            if (started) {
                audioCapture_ = AudioCaptureState::Recording;
                Log::Info(LogSandboxHost, "The sound capture starts at frame {Frame}", pumped_);
            } else if (started.Error() != ErrorCode::NotReady ||
                       pumped_ >= AudioCaptureDeadlineFrames) {
                Log::Error(LogSandboxHost, "The sound capture could not be started: {Error}",
                           ErrorCodeName(started.Error()));
                audioCapture_ = AudioCaptureState::Failed;
                engine.RequestExit();
            }
        } else if (audioCapture_ == AudioCaptureState::Recording &&
                   !audio->IsOutputCaptureActive()) {
            // 쓰지 못한 까닭은 엔진이 로그로 남긴다.
            audioCapture_ = audio->LastOutputCaptureResult() ? AudioCaptureState::Written
                                                             : AudioCaptureState::Failed;
            if (options_.exitAfterAudio) {
                engine.RequestExit();
            }
        }
    }

    // 프레임 고정 소리면 이 프레임 길이만큼 렌더하고 소비한다. 나머지는 다음 프레임으로 넘겨 전체
    // 길이가 프레임 수와 정확히 맞는다.
    void RenderFrameAudio(Engine& engine) noexcept {
        auto* audio =
            options_.audioFrameRate != 0 ? engine.GetSubsystem<AudioEngineSubsystem>() : nullptr;
        audio::AudioOutputDevice* device = audio != nullptr ? audio->Device() : nullptr;
        if (device == nullptr || device->NullOutput() == nullptr) {
            return;
        }

        const audio::AudioOutputFormat& format = device->Info().format;
        audioRemainder_ += format.sampleRate;
        uint32 frames = audioRemainder_ / options_.audioFrameRate;
        audioRemainder_ %= options_.audioFrameRate;
        device->RenderAvailable();
        while (frames != 0) {
            const uint32 chunk = math::Min(frames, format.callbackFrames);
            device->NullOutput()->Pump(chunk);
            device->RenderAvailable();
            frames -= chunk;
        }
    }

#if SANDBOX_EDITOR_SOURCE
    // 공급을 판정한다(MDS-4). 처음 가라앉은 프레임 S에서 capture 프레임을 S + K, 종료 프레임을
    // S + K + 1로 정하고, 종료 프레임에 Engine 종료를 요청한다(capture pixel은 S + K 프레임의
    // FinishFrame에서 읽히고 PNG는 Shutdown 뒤에 쓴다).
    void UpdateShowcaseSupply(Engine& engine) noexcept {
        if (supply_ == nullptr || supplyConnection_ == nullptr) {
            return;
        }

        const bool sourceBusy =
            options_.editorSource != nullptr && options_.editorSource->HasPendingWork();
        const bool wasSettled = supply_->IsSettled();
        (void)supply_->Update(*supplyConnection_, shaders::Host(), sourceBusy, pumped_);
        if (!wasSettled && supply_->IsSettled()) {
            options_.captureAtFrame = pumped_ + options_.captureAfterSupply;
            supplyExitFrame_ = options_.captureAtFrame + 1;
        }

        if (supplyExitFrame_ != 0 && pumped_ == supplyExitFrame_) {
            supplyExitRequested_ = true;
            engine.RequestExit();
        }
    }

#endif
    // 레벨 검사의 프레임 끝 일을 부른다(소스 쇼케이스와 같은 자리). World가 없으면(맵 여는 중)
    // 건너뛴다.
    void UpdateLevelCheck(Engine& engine) noexcept {
        if (levelCheck_ == nullptr || levelCheckConnection_ == nullptr) {
            return;
        }

        ++levelCheckFrames_;
        (void)options_.client->WithInstance([&](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            if (world == nullptr) {
                return;
            }

#if SANDBOX_EDITOR_SOURCE
            const bool busy =
                options_.editorSource != nullptr && options_.editorSource->HasPendingWork();
#else
            const bool busy = false;
#endif
            ObjectHandle player;
            (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                           [&player](LocalPlayer& local) noexcept {
                                               player = local.PlayerControllerHandle();
                                           });
            const SourceShowcaseFrame frame{
                *world, *levelCheckConnection_, shaders::Host(), *screen_, player,
                busy,   levelCheckFrames_};
            ObjectAccessScope scope(world->Access());
            if (levelCheck_->Update(frame)) {
                engine.RequestExit();
            }
        });
    }

#if SANDBOX_EDITOR_SOURCE
    // 소스 쇼케이스의 프레임 끝 일을 부른다. World가 없으면(맵 여는 중) 건너뛴다.
    void UpdateSourceShowcase(Engine& engine) noexcept {
        if (sourceShowcase_ == nullptr || sourceConnection_ == nullptr) {
            return;
        }

        ++sourceShowcaseFrames_;
        (void)options_.client->WithInstance([&](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            if (world == nullptr) {
                return;
            }

            const bool busy =
                options_.editorSource != nullptr && options_.editorSource->HasPendingWork();
            ObjectHandle player;
            (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                           [&player](LocalPlayer& local) noexcept {
                                               player = local.PlayerControllerHandle();
                                           });
            const SourceShowcaseFrame frame{
                *world, *sourceConnection_,   shaders::Host(), *screen_, player,
                busy,   sourceShowcaseFrames_};
            ObjectAccessScope scope(world->Access());
            if (sourceShowcase_->Update(frame)) {
                engine.RequestExit();
            }
        });
    }

#endif
    // --- AppLifecyclePump::Host ---

    void PumpWindow() noexcept override {
        options_.window->PumpEvents(queue_);
        // 잃은 surface는 렌더 lane이 스왑체인을 놓은 뒤(handshake) 놓았다고 알린다(Android 창 파괴
        // gate — Docs/Design/AndroidPlatform.ko.md 4절). iOS는 알린 뒤 앱을 바로 멈출 수 있으므로
        // 뒤로 갔다는 이벤트를 먼저 전한다.
        if (options_.window->ConsumeSurfaceLost()) {
            lifecycle_.Dispatch(*pumping_);
            if (screen_ != nullptr && screen_->IsRunning()) {
                screen_->ReleaseSurface();
            }

            options_.window->AcknowledgeSurfaceLost();
        }
    }

    void WaitForWork() noexcept override {
        platform::WaitForMessages(platform::InfiniteTimeout);
    }

    bool IsExitRequested() noexcept override {
        return launch::IsTerminationRequested() || options_.window->IsCloseRequested();
    }

    static void PumpLaneWindow(void* raw) noexcept {
        auto* self = static_cast<HostLoopBridge*>(raw);
        if (self->options_.window != nullptr) {
            self->options_.window->PumpEvents(self->queue_);
        }
    }

    // 오디오 장치가 이 프레임까지 준비되지 않으면 녹음 실패다.
    static constexpr uint64 AudioCaptureDeadlineFrames = 120;
    // 프레임 고정 소리에서 다음 프레임으로 넘기는 몫이다(표본 수 × audioFrameRate의 나머지).
    uint32 audioRemainder_ = 0;

    input::InputQueue& queue_;
    Options options_;
    AudioCaptureState audioCapture_ = AudioCaptureState::Waiting;
    AppLifecyclePump lifecycle_;
    // PumpEvents가 도는 동안의 엔진이다(PumpWindow가 이벤트를 전한다).
    Engine* pumping_ = nullptr;
    // 스플래시 넘기기다: 첫 화면의 판정과 그것이 끝났는지, 주 창을 보였는지(보인 다음 프레임에
    // 스플래시를 숨긴다).
    FirstScreenGate firstScreen_{render::MaxFrameSlots,
                                 MaxFirstContentWaitSeconds* NanosecondsPerSecond};
    bool firstScreenDone_ = false;
    bool windowShown_ = false;
    screen::ScreenHost* screen_ = nullptr;
    CookedTextureLibrary* textures_ = nullptr;
    bool listedTexturesRequested_ = false;
    RenderSceneCaches* sceneCaches_ = nullptr;
    RenderSceneConnection* sceneConnection_ = nullptr;
    // 게임 viewport UI 에셋 해석기(선택)와 지난 Update가 읽는 키를 남겼는지다.
    ui::UiAssetBrushes* brushes_ = nullptr;
    bool brushesLoading_ = false;
    // HUD 표시줄 준비 캡처의 준비 프레임(R)·종료 프레임(R + K + 1)이다. 0이면 아직 아니다.
    uint64 hudReadyFrame_ = 0;
    uint64 hudReadyExitFrame_ = 0;
    bool hudReadyExitRequested_ = false;
    bool conversationFailed_ = false;
    bool hudReadyWarned_ = false;
    // 지형 준비 캡처다: 컴포넌트 에셋이 다 왔는지와 그때까지 넘긴 프레임 수, 준비 프레임(R), 종료
    // 프레임(R + K + 1)이다. 프레임이 0이면 아직 아니다.
    bool terrainAssetsReady_ = false;
    uint64 terrainReadyAfter_ = 0;
    uint64 terrainReadyFrame_ = 0;
    uint64 terrainReadyExitFrame_ = 0;
    bool terrainReadyExitRequested_ = false;
    // 준비 프레임에 읽은 월드 패널의 자리다.
    SandboxWorldPanelState worldPanel_;
    // 장면 준비 캡처의 준비 프레임(R)이다. 0이면 아직 아니다.
    uint64 sceneReadyFrame_ = 0;
    bool sceneReadyExitRequested_ = false;
    StreamingCellsCapture streamingCells_;
    bool streamingCellsFailed_ = false;
    TextureStreamingCapture textureStreaming_;
    bool textureStreamingFailed_ = false;
    // 찍기 전에 할 일을 마쳐 장면 시계를 다시 세기 시작했다.
    bool textureStreamingDone_ = false;
    // 이 프레임에 텍스처 캐시의 갱신이 쓴 시간이다.
    uint64 textureUpdateNanoseconds_ = 0;
    // 장면이 기다리는 것이 없는 프레임이 이어진 수다(waitForSceneLoads).
    uint32 settledFrames_ = 0;
    VolumeLightmapReport volumeLightmap_;
    input::InputState input_;
    InputEventLog inputLog_;
    // 게임 HUD(선택)와 게임 입력 거르기, 그 결과 버퍼다.
    SandboxGameHud* hud_ = nullptr;
    SkyCarrierViewport* carrier_ = nullptr;
    GameInputFilter filter_;
    Array<input::InputEvent> toGame_;
    // viewport에 마지막으로 알린 창 focus다(GameViewportUi 기본과 같이 참에서 시작한다).
    bool viewportFocused_ = true;
    // 게임에 넣는 화면의 크기와 커서다(ShareGameScreen).
    GameScreenState gameScreen_;
    uint64 pumped_ = 0;
    // 지난 프레임까지 본 큐 손실 수다.
    uint64 droppedSeen_ = 0;
    // 지난 프레임에 0이 아닌 진동을 쓴 패드 비트다(빠진 플레이어의 패드를 멈춘다).
    uint32 activeMotorPads_ = 0;
    // 창 모드 다음 프레임 끝 목표 시각(MonotonicNanoseconds)이다. 0이면 아직 없다.
    uint64 deadline_ = 0;
    platform::PreciseSleeper sleeper_;
    // 레벨 검사와 그 장면 연결, 붙인 뒤의 프레임 수다. 붙이지 않았으면 null이다.
    LevelCheck* levelCheck_ = nullptr;
    const RenderSceneConnection* levelCheckConnection_ = nullptr;
    uint64 levelCheckFrames_ = 0;
#if SANDBOX_EDITOR_SOURCE
    // 쇼케이스 공급 판정(MDS-4)과 그 장면 연결이다. 붙이지 않았으면 null이다.
    MaterialShowcaseSupply* supply_ = nullptr;
    const RenderSceneConnection* supplyConnection_ = nullptr;
    // 공급 판정 캡처의 종료 프레임(S + K + 1)이다. 0이면 아직 가라앉지 않았다.
    uint64 supplyExitFrame_ = 0;
    bool supplyExitRequested_ = false;
    // 소스 쇼케이스와 그 장면 연결, 붙인 뒤의 프레임 수다. 붙이지 않았으면 null이다.
    SourceShowcase* sourceShowcase_ = nullptr;
    const RenderSceneConnection* sourceConnection_ = nullptr;
    uint64 sourceShowcaseFrames_ = 0;
#endif
};

// 창 모드의 창을 만든다. 스플래시가 떠 있으면 숨긴 채 만든다(첫 프레임 뒤 보인다 — HostLoopBridge).
// 실패는 Error를 남기고 그대로 돌려준다(호스트는 실패 코드로 끝난다).
Result<UniquePtr<platform::Window>> CreateSandboxWindow(Allocator& allocator, uint32 width,
                                                        uint32 height, bool visible) noexcept {
    platform::WindowDesc desc;
    desc.title = "Rocks Sandbox";
    desc.width = width;
    desc.height = height;
    desc.visible = visible;
    platform::WindowCreateReport report;
    auto window = platform::Window::Create(allocator, desc, &report);
    if (!window) {
        Log::Error(platform::LogPlatformWindow,
                   "Window creation failed at {Call}: {Error} (OS error {OsError})",
                   StringView(report.call), ErrorCodeName(window.Error()), report.osError);
    }

    // --window-size는 픽셀이다. 만들 때는 화면 배율을 곱한 크기가 된다.
    if (window && window.Value()->DpiScale() != 1.0f) {
        if (auto sized = window.Value()->SetClientPixels(
                IntVec2(static_cast<int32>(desc.width), static_cast<int32>(desc.height)));
            !sized) {
            return Result<UniquePtr<platform::Window>>::Failure(sized.Error());
        }
    }

    return window;
}

// 게임패드 backend를 만든다. 없으면 Info 한 줄만 남기고 null을 돌려준다(키보드·마우스로 돈다).
UniquePtr<platform::GamepadBackend> CreateSandboxGamepads(Allocator& allocator) noexcept {
    auto gamepads = platform::GamepadBackend::Create(allocator);
    if (!gamepads) {
        Log::Info(LogSandboxHost, "Gamepad input is not available: {Error}",
                  ErrorCodeName(gamepads.Error()));
        return UniquePtr<platform::GamepadBackend>();
    }

    return Move(gamepads.Value());
}

// 호스트 서비스를 등록한다(Docs/Design/ModuleLoader 3.12절). 서비스는 선택이라 실패하면
// Warning을 남기고 모듈은 서비스 없이 시작한다.
template <class Service>
void RegisterHostService(HostServices& services, Service& service) noexcept {
    if (auto registered = services.Register(service); !registered) {
        Log::Warning(LogSandboxHost, "Host service {Service} could not be registered: {Error}",
                     StringView(HostServiceTraits<Service>::Key().name),
                     ErrorCodeName(registered.Error()));
    }
}

// APK 안 파일 확인이다(Android APK만 — Docs/Design/AndroidPlatform.ko.md 7절). 패키저가 넣은
// assets/SandboxProbe.txt를 platform::ApkFileSystem으로 읽어 로그로 남긴다. APK가 없는 플랫폼은
// Unsupported라 아무것도 하지 않는다.
void LogApkProbe() noexcept {
    constexpr char ProbePath[] = "SandboxProbe.txt";
    constexpr usize ProbeBytes = sizeof(ProbePath) - 1;
    platform::FileSystem& apk = platform::ApkFileSystem();
    platform::FileHandle* handle = nullptr;
    const platform::FileStatus opened =
        apk.Open(ProbePath, ProbeBytes, platform::FileOpenMode::ReadExisting, handle);
    if (opened.code == platform::FileCode::Unsupported) {
        return;
    }

    if (!opened) {
        Log::Warning(LogSandboxHost, "APK asset {Path} could not be opened", StringView(ProbePath));
        return;
    }

    char text[64] = {};
    const platform::FileTransfer read = handle->Read(text, sizeof(text) - 1);
    uint64 size = 0;
    (void)handle->Size(size);
    (void)handle->Close();
    handle->Destroy();
    usize length = read.bytes;
    while (length != 0 && (text[length - 1] == '\n' || text[length - 1] == '\r')) {
        --length;
    }

    Log::Info(LogSandboxHost, "APK asset {Path} ({Size} bytes): {Text}", StringView(ProbePath),
              size, StringView(text, length));
}

// `--export-sparks-dictionary <path>`다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.6절 h2-D4): 엔진
// 태그 사전·GameInstance 액션 이름 사전·호스트 설정 문맥으로 Sparks 리터럴 사전을 path에 쓴다.
// 실패하면 원인을 로그로 남기고 false다.
bool ExportSandboxSparksDictionary(Allocator& allocator, Engine& engine, GameInstanceClient& client,
                                   const config::ConfigContext& settings,
                                   StringView path) noexcept {
#if SANDBOX_SPARKS_DICTIONARY_EXPORT
    auto fileName = Path::FileName(path);
    auto directory = Path::Directory(path);
    if (!fileName || !directory || fileName.Value().IsEmpty()) {
        Log::Error(LogSandboxHost, "Sparks dictionary path '{Path}' has no file name", path);
        return false;
    }

    const StringView folder = directory.Value().IsEmpty() ? StringView(".") : directory.Value();
    auto exported = client.WithInstance(
        [&](GameInstance& instance) noexcept -> Result<sparks::SparksDictionaryExportOutcome> {
            sparks::SparksDictionarySources sources;
            sources.tags = &engine.Tags();
            sources.actions = &instance.ActionNames();
            sources.settings = &settings;
            return sparks::ExportSparksDictionary(platform::PhysicalFileSystem(), allocator, folder,
                                                  fileName.Value(), sources);
        });
    if (!exported) {
        Log::Error(LogSandboxHost, "Sparks dictionary '{Path}' could not be written: {Error}", path,
                   ErrorCodeName(exported.Error()));
        return false;
    }

    Log::Info(LogSandboxHost, "Sparks dictionary '{Path}' {State}", path,
              exported.Value().written ? StringView("written") : StringView("unchanged"));
    return true;
#else
    static_cast<void>(allocator);
    static_cast<void>(engine);
    static_cast<void>(client);
    static_cast<void>(settings);
    Log::Error(
        LogSandboxHost,
        "Sparks dictionary '{Path}' was not written: Release builds have no dictionary export",
        path);
    return false;
#endif
}

// 문자열 설정의 지금 값이다(등록되지 않았으면 빈 값).
StringView SandboxStringSetting(const config::ConfigContext& settings, StringView name) noexcept {
    auto setting = settings.FindConsoleSetting(name);
    return setting ? settings.ConsoleValue(setting.Value()).string.View() : StringView();
}

// 실행의 쿠킹 루트를 root에 쓴다(EngineAssets와 같은 규칙): asset.cooked_root(설정·`--set=` — 시험
// 콘텐츠 쿠킹 등)가 있으면 그것(configured = true), 없으면 엔진 전용 기본값(`asset-cook --engine
// --profile=<asset.runtime_profile>`)이다. engineDirectory는 비어 있지 않다(그래서 실행 파일
// 폴더는 쓰이지 않는다). 오류: 할당 실패.
Result<void> FindSandboxCookedRoot(StringView engineDirectory,
                                   const config::ConfigContext& settings, String& root,
                                   bool& configured) noexcept {
    const StringView chosen = SandboxStringSetting(settings, "asset.cooked_root");
    configured = !chosen.IsEmpty();
    return ResolveCookedRoot(
        chosen, engineDirectory,
        ResolveRuntimeProfile(SandboxStringSetting(settings, "asset.runtime_profile")),
        StringView(), root);
}

// 쿠킹 결과의 매니페스트가 있는가다(ShaderSystem 16.1절 SSD48, RenderBase 18.5절 7항).
bool HasEngineCook(Allocator& allocator, StringView engineDirectory,
                   const config::ConfigContext& settings) noexcept {
    String root(allocator);
    bool configured = false;
    if (engineDirectory.IsEmpty() ||
        !FindSandboxCookedRoot(engineDirectory, settings, root, configured) ||
        !root.TryAppend("/") || !root.TryAppend(CookedManifestFileName)) {
        return false;
    }

    bool exists = false;
    const bool found =
        platform::PhysicalFileSystem().FileExists(root.CStr(), root.View().ByteCount(), exists) &&
        exists;
    // 직접 정한 루트라면 쿠킹이 실패했거나 경로가 틀린 것이다. 기본 루트에 없는 것은 보통이다.
    if (!found && configured) {
        Log::Warning(LogSandboxHost,
                     "asset.cooked_root has no cooked manifest at {Path}; the engine runs without "
                     "cooked content. Check the path and that the cook was published",
                     root.View());
    }

    return found;
}

// 엔진 셰이더 호스트에 붙인 쿠킹 라이브러리 소스다(SSD48). 파괴하면 떼고 놓는다 — 렌더 장치·
// lane(ScreenHost)보다 먼저 선언해 그 뒤에 파괴한다.
class CookedShaderAttachment {
public:
    explicit CookedShaderAttachment(render::EngineShaderHost& host) noexcept : host_(host) {
    }

    ~CookedShaderAttachment() noexcept {
        if (source_) {
            host_.DetachCookedLibraries(*source_);
        }
    }

    CookedShaderAttachment(const CookedShaderAttachment&) = delete;
    CookedShaderAttachment& operator=(const CookedShaderAttachment&) = delete;

    // 엔진 에셋 Subsystem의 매니페스트(backend·셰이더 라이브러리 행 사본)로 소스를 만들어 붙인다.
    void Attach(Allocator& allocator, const EngineAssetsSubsystem& assets) noexcept {
        auto created = render::CookedManifestShaderLibraries::TryCreate(
            allocator, platform::PhysicalFileSystem(), assets.Manifest(), assets.CookedRoot());
        if (!created || !host_.AttachCookedLibraries(*created.Value())) {
            Log::Warning(LogSandboxHost,
                         "The cooked engine shader libraries could not be attached; the shader "
                         "provider is used");
            return;
        }

        source_ = Move(created.Value());
        Log::Info(LogSandboxHost, "Engine shaders come from the cooked engine libraries at {Root}",
                  assets.CookedRoot());
    }

    const render::CookedShaderLibrarySource* Source() const noexcept {
        return source_.Get();
    }

private:
    render::EngineShaderHost& host_;
    UniquePtr<render::CookedManifestShaderLibraries> source_;
};

// 출력·마이크 backend, 디코더, 음성 codec 등록부를 엔진 수명 동안 호스트 서비스에 올린다
// (Docs/Design/AudioSystem 3.35.11·3.37.1절). AudioMiniaudio·AudioOpus 모듈 Startup이 엔진 묶음
// 시작(엔진 Initialize) 때 여기에 factory를 넣으므로 그보다 먼저 올려야 한다(늦으면 조용히 빠진다).
// RunEngine의 중간 반환에서도 떼도록 소멸자가 Unregister한다(엔진보다 먼저 선언해 엔진 뒤에
// 소멸한다).
class AudioHostRegistries {
public:
    explicit AudioHostRegistries(HostServices& services) noexcept : services_(services) {
        backendsRegistered_ = services_.Register(backends_).IsOk();
        decodersRegistered_ = services_.Register(decoders_).IsOk();
        captureRegistered_ = services_.Register(capture_).IsOk();
        voiceCodecsRegistered_ = services_.Register(voiceCodecs_).IsOk();
    }

    ~AudioHostRegistries() noexcept {
        if (voiceCodecsRegistered_) {
            (void)services_.Unregister(voiceCodecs_);
        }

        if (captureRegistered_) {
            (void)services_.Unregister(capture_);
        }

        if (decodersRegistered_) {
            (void)services_.Unregister(decoders_);
        }

        if (backendsRegistered_) {
            (void)services_.Unregister(backends_);
        }
    }

    AudioHostRegistries(const AudioHostRegistries&) = delete;
    AudioHostRegistries& operator=(const AudioHostRegistries&) = delete;

private:
    HostServices& services_;
    audio::AudioOutputBackendRegistry backends_;
    audio::AudioDecoderRegistry decoders_;
    audio::AudioCaptureBackendRegistry capture_;
    voicechat::VoiceCodecRegistry voiceCodecs_;
    bool backendsRegistered_ = false;
    bool decodersRegistered_ = false;
    bool captureRegistered_ = false;
    bool voiceCodecsRegistered_ = false;
};

// 웹 페이지 엔진 자리를 엔진 수명 동안 호스트 서비스에 올린다. WebBrowserChromium 모듈 Startup이
// 엔진 묶음 시작 때 넣고, HUD가 자기 Application에
// 잇는다(Docs/Design/UiToolkit/54-WebBrowser.ko.md). AudioHostRegistries와 같은 순서 규칙이다.
class BrowserHostRegistry {
public:
    explicit BrowserHostRegistry(HostServices& services) noexcept
        : services_(services), registered_(services.Register(browsers_).IsOk()) {
    }

    ~BrowserHostRegistry() noexcept {
        if (registered_) {
            (void)services_.Unregister(browsers_);
        }
    }

    BrowserHostRegistry(const BrowserHostRegistry&) = delete;
    BrowserHostRegistry& operator=(const BrowserHostRegistry&) = delete;

private:
    HostServices& services_;
    web::BrowserEngineRegistry browsers_;
    bool registered_ = false;
};

// 소리를 실제 시간이 아니라 프레임에 맞춰 렌더하는 오디오 엔진 선택이다(`--capture-audio`와
// `--fixed-frame-delta`). 장치를 열지 않고 HostLoopBridge가 프레임마다 한 프레임 길이만큼 돌린다.
// 엔진보다 먼저 선언해 엔진 뒤에 소멸한다.
class FrameLockedAudio {
public:
    FrameLockedAudio(HostServices& services, bool enabled) noexcept : services_(services) {
        options_.controlMode = AudioControlMode::Inline;
        options_.renderMode = audio::AudioRenderMode::Manual;
        options_.nullMode = audio::NullAudioOutputMode::Manual;
        options_.useBackend = false;
        registered_ = enabled && services_.Register(options_).IsOk();
    }

    ~FrameLockedAudio() noexcept {
        if (registered_) {
            (void)services_.Unregister(options_);
        }
    }

    FrameLockedAudio(const FrameLockedAudio&) = delete;
    FrameLockedAudio& operator=(const FrameLockedAudio&) = delete;

    bool Registered() const noexcept {
        return registered_;
    }

private:
    HostServices& services_;
    AudioEngineHostOptions options_;
    bool registered_ = false;
};

// 엔진을 GameInstance(기본 맵 "Main" — PlayerStart, 첫 LocalPlayer의 SandboxPawn)로 돌린다
// (Docs/Design/EngineRuntime 21.5절). 헤드리스는 고정 delta로 options.frames만큼, 창 모드는 실제
// 시간으로 창이 닫히거나 frames(0이면 상한 없음)까지 돈다. 프레임 입력 상태를 첫 LocalPlayer의 입력
// 소스로 건다. 엔진 실패 원인은 엔진이 한 번 기록한다(호스트는 다시 기록하지 않는다).
// 마지막 화면 capture를 RGBA8 PNG로 쓴다(`--capture` — Docs/Design/Renderer 23.7절 RS0b4e). lane이
// 멈춘 뒤 부른다. 실패는 Error 로그 후 false다.
bool WriteScreenCapture(Allocator& allocator, const screen::ScreenHost* screen,
                        const char* path) noexcept {
    if (screen == nullptr) {
        Log::Error(LogSandboxHost, "No screen capture: the window render path did not start");
        return false;
    }

    const screen::ScreenRenderer& renderer = screen->Renderer();
    const Array<uint8>& pixels = renderer.CapturedPixels(0);
    if (pixels.IsEmpty() || renderer.CaptureWidth() == 0) {
        Log::Error(LogSandboxHost,
                   "No screen capture was taken (frames too few or capture failed)");
        return false;
    }

    if (!WritePngFile(allocator, path, pixels.View(), renderer.CaptureWidth(),
                      renderer.CaptureHeight())) {
        return false;
    }

    Log::Info(LogSandboxHost, "Screen capture written: {Path} ({Width}x{Height})", StringView(path),
              renderer.CaptureWidth(), renderer.CaptureHeight());
    // check_polyte_level.sh가 읽는 줄이다. 화면으로 남긴 바로 그 프레임의 수다.
    const screen::ScreenTerrainRows& terrain = renderer.CapturedTerrainRows(0);
    if (terrain.heightmap + terrain.polyte + terrain.waiting != 0) {
        Log::Info(LogSandboxHost,
                  "Terrain components in the capture: heightmap {Heightmap}, Polyte {Polyte}, "
                  "waiting {Waiting}",
                  terrain.heightmap, terrain.polyte, terrain.waiting);
    }

    return true;
}

// 마지막으로 담은 생성 프레임을 RGBA8 PNG로 쓴다(`--capture-generated` — Docs/Design/Renderer
// 57.7절). lane이 멈춘 뒤 부른다. 생성 프레임이 없었으면 Error 로그 후 false다.
bool WriteGeneratedCapture(Allocator& allocator, const screen::ScreenHost* screen,
                           const char* path) noexcept {
    if (screen == nullptr || screen->Renderer().GeneratedPixels().IsEmpty()) {
        Log::Error(LogSandboxHost, "No generated frame was captured (frame generation is off, not "
                                   "supported, or had no history yet)");
        return false;
    }

    const screen::ScreenRenderer& renderer = screen->Renderer();
    if (!WritePngFile(allocator, path, renderer.GeneratedPixels().View(), renderer.CaptureWidth(),
                      renderer.CaptureHeight())) {
        return false;
    }

    Log::Info(LogSandboxHost, "Generated frame capture written: {Path} ({Width}x{Height})",
              StringView(path), renderer.CaptureWidth(), renderer.CaptureHeight());
    return true;
}

#if SANDBOX_EDITOR_SOURCE
// 소스 모드의 장치 backend다(화면 장치 선택과 소스 형식의 graphics backend 한 쌍).
struct SandboxSourceBackend {
    screen::ScreenBackend screen = screen::ScreenBackend::Auto;
    graphics::Backend graphics = graphics::Backend::D3D12;
};

// 소스 모드의 장치 backend를 정한다(Docs/Design/RocksStrata 39.3절 3 — 소스는 Engine 전에 형식이
// 정해져야 한다). `--graphics`가 고르면 그것이고 auto면 플랫폼 기본(Windows D3D12, macOS Metal,
// 그 밖 Vulkan)이다. 창 장치도 이 backend 하나로 만든다(소스 형식과 장치 형식이 같아야 머티리얼
// 묶음을 쓴다).
SandboxSourceBackend ResolveSandboxSourceBackend(screen::ScreenBackend requested) noexcept {
    switch (requested) {
    case screen::ScreenBackend::D3D12:
    case screen::ScreenBackend::D3D12Warp:
        return {requested, graphics::Backend::D3D12};
    case screen::ScreenBackend::D3D11:
        return {requested, graphics::Backend::D3D11};
    case screen::ScreenBackend::Vulkan:
        return {requested, graphics::Backend::Vulkan};
    case screen::ScreenBackend::OpenGL:
        return {requested, graphics::Backend::OpenGL};
    case screen::ScreenBackend::Metal:
        return {requested, graphics::Backend::Metal};
    case screen::ScreenBackend::Auto:
        break;
    }

    SandboxSourceBackend chosen{screen::ScreenBackend::Vulkan, graphics::Backend::Vulkan};
    if constexpr (IsWindows) {
        chosen = {screen::ScreenBackend::D3D12, graphics::Backend::D3D12};
    } else if constexpr (IsMac) {
        chosen = {screen::ScreenBackend::Metal, graphics::Backend::Metal};
    }

    Log::Info(LogSandboxHost,
              "The editor asset source uses the platform graphics backend {Backend} for auto",
              StringView(graphics::BackendName(chosen.graphics)));
    return chosen;
}

#endif

// 지금 World에서 tag를 가진 Actor를 첫 플레이어의 시점으로 삼는다(`--view-tag`). 여럿이면 먼저 만든
// 것이다. 못 하면 까닭을 Error로 남기고 거짓이다.
bool LookThroughTaggedActor(GameInstanceClient& client, StringView tag) noexcept {
    ErrorCode error = ErrorCode::NotFound;
    const char* problem = "no actor of the level has the tag";
    auto looked = client.WithInstance([&](GameInstance& instance) noexcept {
        World* world = instance.CurrentWorld();
        if (world == nullptr) {
            problem = "no world is open";
            return;
        }

        ObjectHandle viewpoint;
        if (auto name = world->Objects().Names()->TryFind(tag); name) {
            uint64 first = NumericLimits<uint64>::Max();
            world->ForEachActor([&](ObjectHandle actor) noexcept {
                auto tagged = world->With<Actor>(
                    actor, [&](Actor& value) noexcept { return value.HasTag(name.Value()); });
                auto order = world->GetSpawnOrder(actor);
                if (tagged && tagged.Value() && order && order.Value() < first) {
                    first = order.Value();
                    viewpoint = actor;
                }
            });
        }

        if (viewpoint.IsNull()) {
            return;
        }

        ObjectHandle player;
        (void)instance.WithLocalPlayer(
            instance.LocalPlayerAt(0),
            [&player](LocalPlayer& local) noexcept { player = local.PlayerControllerHandle(); });
        auto switched =
            world->With<PlayerController>(player, [&viewpoint](PlayerController& value) noexcept {
                value.SetViewTargetWithBlend(viewpoint);
            });
        error = switched ? ErrorCode::None : switched.Error();
        problem = "the first local player has no controller";
    });
    if (!looked) {
        error = looked.Error();
        problem = "the game instance is not running";
    }

    if (error != ErrorCode::None) {
        Log::Error(LogSandboxHost, "The view could not move to the tag {Tag}: {Reason} ({Error})",
                   tag, StringView(problem), ErrorCodeName(error));
        return false;
    }

    return true;
}

int RunEngine(Allocator& allocator, const EngineHostOptions& options,
              config::ConfigContext& settings, ModuleLoader& modules, StringView engineDirectory,
              splash::SplashScreen* splash, splash::StartupProgress* startup) noexcept {
    LogApkProbe();
    // 엔진 전용 실행의 쿠킹 루트(SSD48 — EngineAssets 10.3.1절 A4f4 5번)다. 엔진 쿠킹 매니페스트가
    // 있을 때만 EngineAssets Subsystem을 넣는다(없으면 그 초기화가 NotFound로 엔진 시작을 막는다 —
    // 개발 트리는 쿠킹 없이 공급자로 돈다).
    EngineAssetsSubsystem::SetEngineOnlyDirectory(engineDirectory);
    const bool engineCook = HasEngineCook(allocator, engineDirectory, settings);
    // 에디터 에셋 소스 모드(`--editor-source` — Docs/Design/RocksStrata 39.3절 3)다. 소스 모드면
    // 쿠킹과 상관없이 EngineAssets를 넣고(준비 서비스가 있어 소스 모드가 된다) 쿠킹 셰이더
    // 라이브러리를 붙이지 않는다(엔진·머티리얼 셰이더는 개발 공급자). 창 장치는 소스 backend로
    // 만든다.
    const bool sourceMode = options.editorSourceProject != nullptr;
    screen::ScreenBackend deviceBackend = options.graphics;
    // 오디오는 늘 넣고(장치가 없으면 Null — 3.35.9절), EngineAssets는 엔진 쿠킹이 있을 때만 넣는다.
    // 렌더 장면 연결 자리(Docs/Design/Renderer 23.7절 RS0b4d)는 늘 넣는다(연결은 렌더 lane을 연 뒤
    // 붙인다 — 그 뒤 만드는 월드가 연결에 등록된다).
    // 게임 viewport UI(Docs/Design/UiToolkit 51.5절 — 게임 HUD)는 늘 넣는다. 엔진 Subsystem
    // catalog가 없어 호스트가 넣고, LocalPlayer의 PlayerScreenUi와 짝이다(아래).
    // 입력 아이콘 자료(51.7절 UG3c4c — HUD 동작 표시줄 아이콘)는 쿠킹이 있을 때만 넣는다.
    const EngineSubsystemType withAssets[] = {
        EngineAssetsSubsystemType(),
        AudioEngineSubsystemType(),
        VoiceChatSubsystemType(),
        RenderSceneEngineSubsystemType(),
        MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi"),
        InputIconSubsystemType()};
    const EngineSubsystemType audioOnly[] = {
        AudioEngineSubsystemType(), VoiceChatSubsystemType(), RenderSceneEngineSubsystemType(),
        MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
    const LocalPlayerSubsystemType playerSubsystems[] = {
        MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi"),
        MakeSubsystemType<LocalPlayerSubsystem, PlayerTouchControls>("PlayerTouchControls")};
    AudioHostRegistries audioRegistries(modules.Services());
    BrowserHostRegistry browserRegistry(modules.Services());
    CookedShaderAttachment cooked(shaders::Host());
    UniquePtr<platform::Window> window;
    UniquePtr<platform::GamepadBackend> gamepads;
    // 창 렌더 경로(Docs/Design/RenderBase 18.5절 1항)다. 엔진보다 먼저 선언해 엔진 Shutdown 뒤에
    // 파괴하고(종료 hook이 쓴다), 창보다 뒤에 선언해 창보다 먼저 파괴한다(스왑체인 → 창).
    UniquePtr<graphics::Device> device;
    UniquePtr<screen::ScreenHost> screenHost;
    // 쿠킹 텍스처 목록이다(18.5절 7항). 준비 callback이 가리키므로 엔진(AssetManager Shutdown)보다
    // 먼저 선언해 뒤에 파괴한다.
    UniquePtr<CookedTextureLibrary> textures;
    // 게임 월드 렌더 장면 캐시·연결이다(RS0b4d). 월드(엔진 Shutdown)보다 오래 살고 텍스처 목록보다
    // 먼저 부서진다.
    UniquePtr<RenderSceneCaches> sceneCaches;
    // 게임 viewport UI 에셋 해석기다(UG3c4c — 장면 캐시·텍스처 목록을 빌리므로 그 뒤에 선언해 먼저
    // 부서진다. 엔진 종료 hook이 먼저 Shutdown한다).
    UniquePtr<ui::UiAssetBrushes> uiBrushes;
    UniquePtr<RenderSceneConnection> sceneConnection;
    if (options.window) {
        auto created = CreateSandboxWindow(allocator, options.windowWidth, options.windowHeight,
                                           splash == nullptr && !options.hiddenWindow);
        if (!created) {
            return 1;
        }

        window = Move(created.Value());
        if (options.fullscreen) {
            if (auto covered = window->SetWindowMode(platform::WindowMode::WindowedFullscreen);
                !covered) {
                Log::Error(LogSandboxHost, "The window could not cover the screen: {Error}",
                           ErrorCodeName(covered.Error()));
                return 1;
            }
        }

        gamepads = CreateSandboxGamepads(allocator);
    }

    input::InputQueue queue(allocator);
    if (auto initialized = queue.TryInitialize(InputQueueCapacity); !initialized) {
        Log::Error(LogSandboxHost, "The input queue could not be allocated: {Error}",
                   ErrorCodeName(initialized.Error()));
        return 1;
    }

    SandboxGame game(AssetId{options.previewMesh}, options.previewPlacement, options.showcase,
                     options.showcaseTour, options.sky, options.showcaseFocus,
                     static_cast<double>(options.showcaseTourStart));
    game.showcaseWaitStart = options.showcaseWaitStart;
    game.showcaseRecolor = options.showcaseRecolor;
    game.debugText = options.debugText;
    game.screenCanvas = options.screenCanvas;
    if (!options.levelPath.IsEmpty()) {
        game.config.defaultMap = LevelPackageMap(options.levelPath, options.levelOptions);
    }

    // 월드 패널 견본의 컴포넌트다. 맵을 채울 때 정해지고 bridge가 읽는다.
    ObjectHandle worldPanel;
    game.worldPanel = options.worldPanel ? &worldPanel : nullptr;
#if SANDBOX_EDITOR_SOURCE
    // 공급 판정 캡처(MDS-4)면 쇼케이스가 스폰한 머티리얼 목록을 받는다(월드는 엔진 Initialize
    // 안에서 채워진다). 판정 객체는 bridge보다 오래 산다.
    const bool supplyCapture = options.captureAfterSupply != 0;
    Array<AssetId> showcaseMaterials(allocator);
    MaterialShowcaseSupply showcaseSupply(allocator);
    if (supplyCapture) {
        game.showcaseMaterials = &showcaseMaterials;
    }
#endif
    // 플레이어 화면 layer(51.5절 — GameViewportUiSubsystem과 함께 넣는다).
    game.config.localPlayerSubsystems = Span<const LocalPlayerSubsystemType>(playerSubsystems);

    if (window) {
        game.config.gameScreenSize =
            IntVec2(static_cast<int32>(window->Width()), static_cast<int32>(window->Height()));
    }

    GameInstanceClient client(allocator, game.config);
    HostLoopBridge::Options hookOptions;
    hookOptions.requestTerminationAtFrame = options.requestTerminationAtFrame;
    hookOptions.injectKeyAtFrames[0] = options.injectKeyAtFrames[0];
    hookOptions.injectKeyAtFrames[1] = options.injectKeyAtFrames[1];
    hookOptions.hudUiOnlyUntilFrame = options.hudUiOnlyUntilFrame;
    hookOptions.resizeAtFrame = options.resizeAtFrame;
    hookOptions.resizeAfterSceneReady = options.resizeAfterSceneReady;
    hookOptions.settingSteps =
        Span<const EngineSettingStep>(options.settingSteps, options.settingStepCount);
    hookOptions.ignoreInput = options.ignoreInput;
    hookOptions.logInput = options.logInput;
    hookOptions.window = window.Get();
    hookOptions.gamepads = gamepads.Get();
    hookOptions.client = &client;
    hookOptions.worldPanel = game.worldPanel;
    hookOptions.pressWorldPanel = options.pressWorldPanel;
    hookOptions.splash = window ? splash : nullptr;
    hookOptions.startup = window && splash != nullptr ? startup : nullptr;
    // 창 렌더 경로를 열면 Shaders 단계에 들어간다(SandboxStartupSteps와 같은 조건 — 8.1절).
    const bool shaderStepDeclared = startup != nullptr && options.window && options.render;
    StartupShaderStep shaderStep(shaderStepDeclared ? startup : nullptr, shaders::Host());
    hookOptions.shaderStep = shaderStepDeclared ? &shaderStep : nullptr;
    hookOptions.captureAudioPath = options.captureAudioPath;
    hookOptions.captureAudioSeconds = options.captureAudioSeconds;
    const bool capturing = options.capturePath != nullptr || options.captureVideoPath != nullptr;
    if (options.captureVideoPath != nullptr) {
        hookOptions.captureAtFrame = options.captureFrame != 0 ? options.captureFrame : 1;
    } else if (capturing) {
        hookOptions.captureAtFrame =
            options.captureFrame != 0 ? options.captureFrame
                                      : (options.frames > 1 ? options.frames - 1 : options.frames);
    }

    // HUD 표시줄 준비 캡처는 준비된 프레임에 capture 프레임을 정한다(상한은 --frames).
    const bool hudReadyCapture = options.captureAfterHudReady != 0;
    if (hudReadyCapture) {
        hookOptions.captureAtFrame = 0;
        hookOptions.captureAfterHudReady = options.captureAfterHudReady;
        hookOptions.hudReadyDeadline = options.frames;
        hookOptions.conversationWhenReady = options.conversation != SandboxConversationKind::None;
        for (usize index = 0; index < options.padInjectionCount; ++index) {
            hookOptions.padInjections[index] = options.padInjections[index];
        }

        hookOptions.padInjectionCount = options.padInjectionCount;
    }

    // 지형 준비 캡처도 준비된 프레임에 capture 프레임을 정한다(상한은 --frames).
    const bool terrainReadyCapture = options.captureAfterTerrainReady != 0;
    if (terrainReadyCapture) {
        hookOptions.captureAtFrame = 0;
        hookOptions.captureAfterTerrainReady = options.captureAfterTerrainReady;
        hookOptions.terrainReadyDeadline = options.frames;
    }

    // 장면 준비 캡처도 준비된 프레임에 capture 프레임을 정한다(상한은 --frames).
    const bool sceneReadyCapture = options.captureAfterSceneReady != 0;
    if (sceneReadyCapture) {
        hookOptions.captureAtFrame = 0;
        hookOptions.captureAfterSceneReady = options.captureAfterSceneReady;
        hookOptions.captureFromStart = options.captureVideoPath != nullptr;
        hookOptions.captureGenerated = options.captureGeneratedPath != nullptr;
        hookOptions.sceneReadyDeadline = options.frames;
        hookOptions.streamingCells = options.streamingCells;
        hookOptions.textureStreaming = options.textureStreaming;
        hookOptions.waitForSceneLoads = options.volumeLightmapSamples;
    }

#if SANDBOX_EDITOR_SOURCE
    // 공급 판정 캡처는 가라앉은 프레임에 capture 프레임을 정한다.
    if (supplyCapture) {
        hookOptions.captureAtFrame = 0;
        hookOptions.captureAfterSupply = options.captureAfterSupply;
    }
#endif

#if SANDBOX_EDITOR_SOURCE
    // 프로젝트 세션·소스 호스트다(39.3절 3). bridge보다 먼저 선언해 Engine·bridge 뒤, 장치·창보다
    // 먼저 부서진다(호스트 소멸이 Stop, 세션 소멸이 Close — Engine이 준비자를 먼저 놓는다).
    SandboxEditorSource editorSource;
    if (sourceMode) {
        const SandboxSourceBackend backend = ResolveSandboxSourceBackend(options.graphics);
        deviceBackend = backend.screen;
        if (!editorSource.Start(allocator, modules, settings,
                                StringView(options.editorSourceProject), backend.graphics)) {
            return 1;
        }

        hookOptions.editorSource = &editorSource;
    }

    // 소스 쇼케이스(지형 장면들 — Docs/Design/Terrain 14.7절)다. 소스를 빌리므로 그 뒤에 만들고,
    // World(엔진)보다 먼저 선언해 오래 산다. capture를 스스로 요청한다.
    UniquePtr<SourceShowcase> sourceShowcase;
    if (IsSourceShowcase(options.showcase)) {
        auto made = CreateSourceShowcase(allocator, options.showcase, *editorSource.Packages(),
                                         options.capturePath);
        if (!made) {
            Log::Error(LogSandboxHost, "The showcase could not be created: {Error}",
                       ErrorCodeName(made.Error()));
            return 1;
        }

        sourceShowcase = Move(made.Value());
        game.sourceShowcase = sourceShowcase.Get();
        hookOptions.captureAtFrame = 0;
    }
#endif

    // 레벨 검사(`--level-check` — Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md
    // 10.20.4절)다. World(엔진)보다 먼저 선언해 오래 산다. capture를 스스로 요청한다.
    UniquePtr<LevelCheck> levelCheck;
    if (options.levelCheck != SandboxLevelCheck::None) {
        auto made = CreateLevelCheck(allocator, options.levelCheck, options.capturePath);
        if (!made) {
            Log::Error(LogSandboxHost, "The level check could not be created: {Error}",
                       ErrorCodeName(made.Error()));
            return 1;
        }

        levelCheck = Move(made.Value());
        hookOptions.captureAtFrame = 0;
    }

    const bool frameLocked = options.captureAudioPath != nullptr && options.fixedFrameDelta;
    const FrameLockedAudio frameLockedAudio(modules.Services(), frameLocked);
    if (frameLocked && !frameLockedAudio.Registered()) {
        Log::Error(LogSandboxHost, "The frame-locked sound options could not be registered");
        return 1;
    }

    hookOptions.audioFrameRate = frameLocked ? options.fixedFrameRate : 0;
    hookOptions.exitAfterAudio = options.captureVideoPath == nullptr;
    HostLoopBridge bridge(allocator, queue, hookOptions);
    EngineConfig config;
    config.hooks = &bridge;
    config.client = &client;
    config.modules = &modules;
    config.maxFrames = options.frames;
    config.settings = &settings;
    config.fixedFrameDeltaSeconds = options.window && !options.fixedFrameDelta ? 0.0
                                    : options.fixedFrameDelta ? 1.0 / options.fixedFrameRate
                                                              : HeadlessFrameSeconds;
    config.registerTypes = &RegisterSandboxEngineHostTypes;
    config.subsystems = engineCook || sourceMode ? Span<const EngineSubsystemType>(withAssets)
                                                 : Span<const EngineSubsystemType>(audioOnly);

    Engine engine(allocator);
    if (startup != nullptr) {
        startup->Enter(splash::StartupStep::Engine);
    }

    if (!engine.Initialize(config)) {
        return 1;
    }

    if (startup != nullptr && !shaderStepDeclared) {
        startup->Enter(splash::StartupStep::FirstFrame);
    }

    const EngineAssetsSubsystem* engineAssets = engine.GetSubsystem<EngineAssetsSubsystem>();
    // 소스 모드를 골랐는데 EngineAssets가 소스를 쓰지 않으면(asset.editor_source를 끈 설정 등)
    // 매니페스트 모드로 조용히 돌지 않고 끝낸다(39.3절 3).
    if (sourceMode && (engineAssets == nullptr || !engineAssets->Stats().editorSource)) {
        Log::Error(LogSandboxHost,
                   "--editor-source was given but EngineAssets is not in editor source mode");
        (void)engine.Shutdown();
        return 1;
    }

    if (engineAssets != nullptr && !sourceMode) {
        cooked.Attach(allocator, *engineAssets);
    }

    // 엔진 묶음·PostEngineInit 모듈이 셰이더 타입을 등록했다. 렌더 lane 시작 전 자리에서 등록부를
    // 닫는다(Docs/Design/RenderBase 9.12절 1항 — 장치가 아직 없어 lane은 화면 마일스톤에서 잇는다).
    if (!shaders::Host().Freeze()) {
        (void)engine.Shutdown();
        return 1;
    }

    // 사전 내보내기는 첫 프레임 전에 쓰고 끝낸다(장치·창을 열지 않는다 — 28.6절 h2-D4).
    if (options.exportSparksDictionaryPath != nullptr) {
        const bool exported = ExportSandboxSparksDictionary(
            allocator, engine, client, settings, StringView(options.exportSparksDictionaryPath));
        const bool stopped = static_cast<bool>(engine.Shutdown());
        return exported && stopped ? 0 : 1;
    }

    // 창 모드면 장치와 렌더 lane을 시작한다. 엔진 셰이더를 열 소스가 없거나(Release·Android)
    // 장치·lane을 만들지 못하면 렌더 없이 계속한다(빈 프레임 경로, 18.5절 1항). 그 구간이 시작 화면
    // Shaders 단계다(첫 프레임까지 — SplashScreen 8.3절).
    if (shaderStepDeclared) {
        shaderStep.Begin();
    }

    if (window && options.render) {
        // 쿠킹 소스가 있으면 그 backend 순서로 장치를 고르고(auto), 셰이더 없는 쿠킹이면 장치를
        // 만들지 않는다(SSD48 — UE 전용 서버의 NullDrv 자리). 소스 모드는 소스 backend 하나로
        // 만든다(deviceBackend — 쿠킹 소스를 붙이지 않는다).
        const render::CookedShaderLibrarySource* source = cooked.Source();
        const bool shaderless = source != nullptr && source->Backends().IsEmpty();
        // 플러그인이 올린 Vulkan 확장 요청·업스케일러 공장(Renderer 50.7절 UP3a2·UP3c — 호스트
        // 서비스, 없으면 null)이다.
        const graphics::VulkanExtensionRequests* vulkanExtensions =
            modules.Services().Find<graphics::VulkanExtensionRequests>();
        const render::TemporalUpscalerRegistry* upscalers =
            modules.Services().Find<render::TemporalUpscalerRegistry>();
        const render::PathTracingDenoiserRegistry* denoisers =
            modules.Services().Find<render::PathTracingDenoiserRegistry>();
        auto create = [&]() noexcept {
            return source != nullptr && deviceBackend == screen::ScreenBackend::Auto
                       ? screen::CreateScreenDeviceInOrder(allocator, source->Backends(),
                                                           options.graphicsValidation,
                                                           vulkanExtensions)
                       : screen::CreateScreenDevice(allocator, deviceBackend,
                                                    options.graphicsValidation, vulkanExtensions);
        };
        if (shaderless) {
            Log::Warning(LogSandboxHost, "Screen rendering is not available (Unsupported): this "
                                         "cook has no shader formats");
        } else if (!screen::CanOpenEngineShaders(shaders::Host())) {
            Log::Info(LogSandboxHost, "Screen rendering is not available: no shader provider or "
                                      "cooked shader libraries");
        } else if (auto created = create()) {
            device = Move(created.Value());
            // 시작 렌더 설정(render.* 시작 CVar — Renderer 53.1절 FU1)과 프로젝트 셰이더 설정이다.
            render::RendererStartupSettings startup = render::RendererStartupSettingsFromCVars();
            if (engineAssets != nullptr) {
                startup.project =
                    render::ProjectShaderSettingsFrom(engineAssets->Manifest().shaderSettings);
                startup.meshDistanceFieldsCooked =
                    render::MeshDistanceFieldsCooked(engineAssets->Manifest().shaderSettings);
            }

            auto host = UniquePtr<screen::ScreenHost>::TryMake(
                allocator, allocator, *device, shaders::Host(), startup, upscalers, denoisers);
            // 창 화면에는 상태 패널(UI overlay)을 켠다(Docs/Design/RenderBase 18.5절 9항 — F1).
            if (host && !capturing) {
                host.Value()->EnableOverlay();
            }

            // 시험용 카메라 경로(--camera-path — Docs/Design/Renderer 29.9절 RS6d3)다.
            if (host) {
                host.Value()->SetCameraPath(options.textureStreaming.sweeps
                                                ? screen::ScreenCameraPath::Sweep
                                                : options.cameraPath);
                host.Value()->SetHudOnly(options.hudOnly);
                host.Value()->SetVolumeLightmapSamplesVisible(options.volumeLightmapSamples);
                if (sceneReadyCapture) {
                    host.Value()->StartSceneClockWhenReady();
                }
            }

            if (host &&
                host.Value()->Start(*window, render::RenderLaneMode::Thread, bridge.LanePump())) {
                screenHost = Move(host.Value());
                screen::ScreenDebugView debugView;
                debugView.radia = static_cast<render::RadiaVisualization>(options.radiaView);
                screenHost->SetDebugView(debugView);
                bridge.AttachScreen(screenHost.Get());
                if (options.captureVideoPath != nullptr) {
                    if (auto opened = screenHost->OpenVideo(options.captureVideoPath); !opened) {
                        Log::Error(LogSandboxHost, "The video output could not be opened: {Path}",
                                   StringView(options.captureVideoPath));
                    }
                }
            }

            // 텍스처 캐시와 쿠킹 텍스처 표시 목록이다. 목록은 처음 넘길 때 요청한다.
            if (EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
                assets != nullptr && screenHost) {
                auto library = UniquePtr<CookedTextureLibrary>::TryMake(
                    allocator, allocator, assets->Manager(), assets->Manifest(), engine.Types(),
                    *screenHost);
                if (library) {
                    textures = Move(library.Value());
                    bridge.AttachTextures(textures.Get());
                }

                // 게임 월드 정적 메시를 Renderer로 그린다(RS0b4d): 메시·머티리얼 캐시와 연결을
                // 만들어 화면과 이미 있는 월드에 붙인다.
                if (textures) {
                    auto caches = UniquePtr<RenderSceneCaches>::TryMake(
                        allocator, allocator, assets->Manager(), screenHost->Lane(),
                        textures->Cache());
                    auto connection =
                        caches ? UniquePtr<RenderSceneConnection>::TryMake(
                                     allocator, allocator, *caches.Value(), screenHost->Lane())
                               : Result<UniquePtr<RenderSceneConnection>>::Failure(caches.Error());
                    if (connection && connection.Value()->Start()) {
                        sceneCaches = Move(caches.Value());
                        sceneConnection = Move(connection.Value());
                        sceneConnection->SetStaticLighting(startup.project.allowStaticLighting);
                        // 소스 실행이면 기본 머티리얼 셰이더 묶음 게시를 기다린다(MDS-3c).
                        sceneConnection->AttachShaderHost(
                            modules.Services().Find<render::EngineShaderHost>());
                        bridge.AttachSceneCaches(sceneCaches.Get());
                        bridge.AttachSceneConnection(sceneConnection.Get());
                        // HUD만 그리는 시험(UG6b 2항)은 장면 연결을 화면·월드에 붙이지 않는다
                        // (캐시는 HUD 에셋 해석기가 쓴다).
                        screenHost->AttachRenderScenes(
                            options.hudOnly ? nullptr : sceneConnection.Get(), sceneCaches.Get());
                        // HUD 아이콘·이미지의 쿠킹 텍스처·머티리얼을 UI id로 푼다(UG3c4c).
                        auto brushes = UniquePtr<ui::UiAssetBrushes>::TryMake(
                            allocator, allocator, engine.Types(), assets->Manifest(),
                            textures->Cache(), sceneCaches->Materials(), screenHost->UiRenderer());
                        if (brushes) {
                            uiBrushes = Move(brushes.Value());
                            uiBrushes->AttachRuntimeMaterials(&sceneConnection->RuntimeMaterials());
                            bridge.AttachUiBrushes(uiBrushes.Get());
                        } else {
                            Log::Warning(LogSandboxHost,
                                         "The HUD asset images are not drawn: the UI asset "
                                         "resolver could not be made ({Error})",
                                         ErrorCodeName(brushes.Error()));
                        }

                        auto* sceneEngine = options.hudOnly
                                                ? nullptr
                                                : engine.GetSubsystem<RenderSceneEngineSubsystem>();
                        if (sceneEngine != nullptr) {
                            sceneEngine->Attach(sceneConnection.Get());
                        }

                        (void)client.WithInstance([&](GameInstance& instance) noexcept {
                            if (options.hudOnly) {
                                return;
                            }

                            World* world = instance.CurrentWorld();
                            auto* scene = world != nullptr
                                              ? world->GetSubsystem<RenderSceneSubsystem>()
                                              : nullptr;
                            if (scene != nullptr) {
                                if (auto attached = scene->AttachConnection(sceneConnection.Get());
                                    !attached) {
                                    Log::Warning(LogSandboxHost,
                                                 "The world render scene could not be attached: "
                                                 "{Error}",
                                                 ErrorCodeName(attached.Error()));
                                }
                            }
                        });
                    } else {
                        Log::Warning(LogSandboxHost,
                                     "World meshes are not rendered: the render scene connection "
                                     "could not start");
                    }
                }
            }
        }
    }

#if SANDBOX_EDITOR_SOURCE
    // 공급 판정 캡처는 장면 연결과 스폰한 머티리얼이 있어야 판정한다(없으면 조용히 통과하지
    // 않고 실패 — 11.6절 MDS-4).
    if (supplyCapture) {
        const char* failure = nullptr;
        if (!sceneConnection) {
            failure = "--capture-after-supply needs the window render path and its render scene "
                      "connection";
        } else if (showcaseMaterials.IsEmpty()) {
            failure = "The material showcase spawned no materials to judge";
        }

        if (failure != nullptr) {
            Log::Error(LogSandboxHost, "{Failure}", StringView(failure));
            (void)engine.Shutdown();
            return 1;
        }

        if (auto set = showcaseSupply.SetMaterials(showcaseMaterials.View()); !set) {
            Log::Error(LogSandboxHost,
                       "The material showcase supply list could not be made: {Error}",
                       ErrorCodeName(set.Error()));
            (void)engine.Shutdown();
            return 1;
        }

        bridge.AttachShowcaseSupply(&showcaseSupply, sceneConnection.Get());
    }

    if (sourceShowcase) {
        if (!sceneConnection) {
            Log::Error(LogSandboxHost, "This showcase needs the window render path and its render "
                                       "scene connection");
            (void)engine.Shutdown();
            return 1;
        }

        bridge.AttachSourceShowcase(sourceShowcase.Get(), sceneConnection.Get());
    }

#endif
    if (levelCheck) {
        if (!sceneConnection) {
            Log::Error(LogSandboxHost,
                       "The level check needs the window render path and its render "
                       "scene connection");
            (void)engine.Shutdown();
            return 1;
        }

        bridge.AttachLevelCheck(levelCheck.Get(), sceneConnection.Get());
    }

    // 렌더 경로가 열리지 않았으면 첫 프레임을 기다리지 않고 Shaders 단계를 닫는다.
    if (shaderStepDeclared && !screenHost) {
        shaderStep.End();
        bridge.ForgetShaderStep();
    }

    // 첫 LocalPlayer(DedicatedServer면 없다)의 입력 소스다. bridge는 엔진 Shutdown 뒤까지 산다.
    auto attached = client.WithInstance([&](GameInstance& instance) noexcept -> Result<void> {
        if (instance.LocalPlayerCount() == 0) {
            return Result<void>::Success();
        }

        return instance.SetLocalPlayerInput(instance.LocalPlayerAt(0), &bridge.Input());
    });
    if (!attached) {
        Log::Error(LogSandboxHost, "Local player input could not be attached: {Error}",
                   ErrorCodeName(attached.Error()));
        (void)engine.Shutdown();
        return 1;
    }

    if (!options.viewTag.IsEmpty() && !LookThroughTaggedActor(client, options.viewTag)) {
        (void)engine.Shutdown();
        return 1;
    }

    // 게임 HUD(Docs/Design/UiToolkit 51.5절 "Sandbox HUD"): 창 렌더 실행은 쿠킹에 있으면 띄우고
    // capture 실행은 --hud일 때만 띄운다(기존 기준 영상이 그대로다). --hud면 못 띄울 때 실패다.
    // 엔진 Shutdown 전에 Hide하고 지운다(붙은 Widget의 Registry가 살아 있을 때).
    // 글꼴은 HUD 뒤에 부수고 렌더 lane을 멈추기(엔진 Shutdown) 전에 부순다.
    UniquePtr<ui::GameFontService> fonts;
    UniquePtr<SandboxGameHud> hud;
    // HUD가 없는 공중 항모 데모의 게임 viewport다(SkyCarrierHud가 전체 화면 층에 붙는다).
    UniquePtr<SkyCarrierViewport> carrierViewport;
    // HUD와 글꼴을 놓는다(HUD의 Element가 셰이퍼를 쓰므로 HUD가 먼저다).
    const auto releaseHud = [&]() noexcept {
        // 월드 위젯의 Element도 셰이퍼를 쓴다.
        if (screenHost) {
            screenHost->ReleaseWorldWidgets(client);
        }

        if (hud) {
            hud->Hide();
            hud.Reset();
        }

        carrierViewport.Reset();

        if (screenHost) {
            screenHost->AttachFonts(nullptr);
        }

        if (auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>()) {
            viewports->SetTextShaper({});
        }

        fonts.Reset();
    };
    if (options.hud && !screenHost) {
        Log::Error(LogSandboxHost, "--hud needs the window render path");
        (void)engine.Shutdown();
        return 1;
    }

    if (screenHost && (!capturing || options.hud)) {
        auto* const engineAssets = engine.GetSubsystem<EngineAssetsSubsystem>();
        if (engineAssets == nullptr) {
            // HUD도 쿠킹 결과에 있어 뜨지 않는다. 디버그 글자가 없는 까닭을 알린다.
            Log::Warning(LogSandboxHost,
                         "The game UI has no text because there is no cooked engine content. Run "
                         "Commandlet asset-cook --engine --profile={Profile}",
                         ResolveRuntimeProfile(
                             SandboxStringSetting(*engine.Settings(), "asset.runtime_profile")));
        } else {
            AssetManager& assets = engineAssets->Manager();
            const EngineFontSettings* const settings = FindEngineFontSettings(engine.Settings());
            auto madeFonts = UniquePtr<ui::GameFontService>::TryMake(allocator, allocator);
            const ui::GameFontAssets use{.defaultFont = DefaultGameFont(settings, assets)};
            const auto loadedFonts =
                madeFonts ? madeFonts.Value()->Load(screenHost->UiRenderer(), assets, use)
                          : Result<void>::Failure(madeFonts.Error());
            if (loadedFonts) {
                fonts = Move(madeFonts.Value());
                screenHost->AttachFonts(fonts.Get(),
                                        EngineFontStyle(settings, EngineFontKind::Small, assets));
                // 엔진이 스스로 만드는 화면(자막 — SubtitleUi)이 이 셰이퍼를 쓴다. HUD는 자기
                // 트리에 따로 받는다.
                if (auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>()) {
                    viewports->SetTextShaper(fonts->Shaper());
                }
            } else {
                // 글꼴은 엔진 Shutdown 전에 놓는다.
                if (madeFonts) {
                    madeFonts.Value().Reset();
                }

                // --hud는 HUD를 요구한 실행이라 실패다. 아니면 HUD는 덤이라 글자 없이 띄운다.
                if (options.hud) {
                    Log::Error(LogSandboxHost, "--hud could not load the game UI fonts: {Error}",
                               ErrorCodeName(loadedFonts.Error()));
                    (void)engine.Shutdown();
                    return 1;
                }

                Log::Warning(LogSandboxHost,
                             "The game HUD is shown without text because its fonts could not be "
                             "loaded: {Error}",
                             ErrorCodeName(loadedFonts.Error()));
            }
        }

        auto made = UniquePtr<SandboxGameHud>::TryMake(allocator, allocator, *window);
        if (made) {
            made.Value()->SetAssetResolver(uiBrushes.Get());
            made.Value()->SetTextShaper(fonts ? fonts->Shaper() : SharedPtr<ui::TextShaper>{});
            made.Value()->SetTextInputEnabled(!options.ignoreInput);
            made.Value()->RequireInventory(options.inventory);
            made.Value()->RequireConversation(options.conversation);
        }

        auto shown = made ? made.Value()->Show(engine, client, *screenHost, options.hud)
                          : Result<bool>::Failure(made.Error());
        if (!shown) {
            if (made) {
                made.Value().Reset();
            }

            releaseHud();
            (void)engine.Shutdown();
            return 1;
        }

        if (shown.Value()) {
            hud = Move(made.Value());
            // UE Slate.UseFixedDeltaTime에 해당한다. bridge는 HUD보다 오래 산다.
            if (options.fixedFrameDelta) {
                hud->Viewport()->App().SetClock(
                    Delegate<double()>::CreateRaw(&bridge, &HostLoopBridge::FixedFrameSeconds));
            }
        }
    }

    // 데모 화면 글자는 덤이 아니라 데모의 일부다: capture에도 보이고, 못 만들면 실패다.
    if (screenHost && !hud && IsDemoShowcase(options.showcase)) {
        auto made = UniquePtr<SkyCarrierViewport>::TryMake(allocator, allocator, *window);
        auto shown = made ? made.Value()->Show(engine, *screenHost, uiBrushes.Get())
                          : Result<void>::Failure(made.Error());
        if (!shown) {
            Log::Error(LogSandboxHost, "The demo viewport could not be made: {Error}",
                       ErrorCodeName(shown.Error()));
            if (made) {
                made.Value().Reset();
            }

            releaseHud();
            (void)engine.Shutdown();
            return 1;
        }

        carrierViewport = Move(made.Value());
        // 사람이 보는 실행에만 톱니 단추가 있다. 시험 인자를 준 실행은 저장한 값을 쓰지 않는다.
        const bool asked = options.graphicsMenu != 0 || options.graphicsOptionsCheck ||
                           options.graphicsChoiceCount != 0;
        if (asked || (!capturing && options.captureAudioPath == nullptr)) {
            const bool remember = !asked && options.frames == 0 && options.showcaseTourStart == 0;
            // 방은 Radia로 시작한다(LightingRoomShowcase.cpp의 후처리).
            const SkyCarrierGraphicsStart start =
                options.showcase == SandboxShowcase::LightingRoom
                    ? SkyCarrierGraphicsStart{"LightingRoomGraphics.json", 2.0f, 2.0f}
                    : SkyCarrierGraphicsStart{};
            auto added = carrierViewport->AddGraphics(engine, client, remember, start);
            for (usize index = 0; added && index < options.graphicsChoiceCount; ++index) {
                added = carrierViewport->ChooseGraphics(options.graphicsChoices[index]);
            }

            if (added && options.graphicsMenu != 0) {
                carrierViewport->OpenGraphics(
                    static_cast<SkyCarrierGraphicsTab>(options.graphicsMenu - 1));
            }

            if (added && options.graphicsOptionsCheck) {
                added = carrierViewport->StartGraphicsCheck();
            }

            if (!added) {
                Log::Error(LogSandboxHost, "The graphics options could not be made: {Error}",
                           ErrorCodeName(added.Error()));
                releaseHud();
                (void)engine.Shutdown();
                return 1;
            }
        }

        if (options.showcaseWaitStart) {
            if (auto added = carrierViewport->AddStart(client); !added) {
                Log::Error(LogSandboxHost, "The start screen could not be made: {Error}",
                           ErrorCodeName(added.Error()));
                releaseHud();
                (void)engine.Shutdown();
                return 1;
            }
        }

        bridge.AttachCarrier(carrierViewport.Get());
    }

    // `--inventory`: 첫 프레임 전에 연다(원인은 OpenInventory가 남긴다).
    if (options.inventory && (!hud || !hud->OpenInventory())) {
        releaseHud();
        (void)engine.Shutdown();
        return 1;
    }

    // `--conversation`: 준비 캡처가 아니면 첫 프레임 전에 연다(원인은 OpenConversation이 남긴다).
    if (options.conversation != SandboxConversationKind::None &&
        (!hud || (options.captureAfterHudReady == 0 && !hud->OpenConversation()))) {
        releaseHud();
        (void)engine.Shutdown();
        return 1;
    }

    if (options.hudUiOnlyUntilFrame != 0) {
        auto uiOnly = hud ? hud->SetUiOnlyInput(true) : Result<void>::Failure(ErrorCode::NotFound);
        if (!uiOnly) {
            Log::Error(LogSandboxHost, "--hud-ui-only-until-frame could not set UiOnly: {Error}",
                       ErrorCodeName(uiOnly.Error()));
            releaseHud();
            (void)engine.Shutdown();
            return 1;
        }
    }

    // 커서가 보여야 패널의 단추를 누를 수 있다.
    if (options.worldPanel) {
        auto shared = hud ? hud->SetGameAndUiInput() : Result<void>::Failure(ErrorCode::NotFound);
        if (!shared) {
            Log::Error(LogSandboxHost, "--world-panel could not set the input mode: {Error}",
                       ErrorCodeName(shared.Error()));
            releaseHud();
            (void)engine.Shutdown();
            return 1;
        }
    }

    if (hud) {
        bridge.AttachGameHud(hud.Get());
    }

    int exitCode = 0;
    // 화면을 열지 못했으면 찍을 그림이 없다. 프레임 상한까지 빈 프레임을 돌리지 않고 끝낸다. 실패는
    // 아래의 쓰는 자리가 남긴다.
    if (capturing && !screenHost) {
        exitCode = 1;
    } else if (!engine.Run()) {
        exitCode = 1;
    }

    if (hud) {
        bridge.AttachGameHud(nullptr);
    }

    bridge.AttachCarrier(nullptr);
    if (carrierViewport) {
        const SkyCarrierGraphicsCheck* const check = carrierViewport->GraphicsCheck();
        if (check != nullptr && (!check->IsFinished() || check->Failures() != 0)) {
            exitCode = 1;
        } else if (exitCode == 0) {
            carrierViewport->SaveGraphics();
        }
    }

#if SANDBOX_EDITOR_SOURCE
    if (sourceShowcase) {
        sourceShowcase->LeaveWorld();
    }

#endif
    if (levelCheck) {
        levelCheck->LeaveWorld();
    }

    releaseHud();
    if (!engine.Shutdown()) {
        exitCode = 1;
    }

    if (options.capturePath != nullptr &&
        !WriteScreenCapture(allocator, screenHost.Get(), options.capturePath)) {
        exitCode = 1;
    }

    if (options.captureGeneratedPath != nullptr &&
        !WriteGeneratedCapture(allocator, screenHost.Get(), options.captureGeneratedPath)) {
        exitCode = 1;
    }

    if (options.captureVideoPath != nullptr) {
        const uint64 written = screenHost ? screenHost->Renderer().VideoFrames() : 0;
        if (written == 0) {
            Log::Error(LogSandboxHost, "The video was not written completely: {Path}",
                       StringView(options.captureVideoPath));
            exitCode = 1;
        } else {
            Log::Info(LogSandboxHost, "Video written: {Path} ({Frames} frames of {Width}x{Height})",
                      StringView(options.captureVideoPath), written,
                      screenHost->Renderer().CaptureWidth(),
                      screenHost->Renderer().CaptureHeight());
        }
    }

    if (options.captureAudioPath != nullptr && !bridge.AudioCaptured()) {
        Log::Error(LogSandboxHost, "The run ended before the sound capture was written: {Path}",
                   StringView(options.captureAudioPath));
        exitCode = 1;
    }

    if (bridge.ConversationFailed()) {
        exitCode = 1;
    }

    // HUD 표시줄 준비 캡처의 결과다(UG3c4c — 준비되지 않았거나 capture 전에 끝났으면 실패).
    if (hudReadyCapture && !bridge.HudReadyExitRequested()) {
        if (bridge.HudReadyFrame() != 0) {
            Log::Error(LogSandboxHost,
                       "The HUD action bar was ready at frame {Ready} but the run ended before the "
                       "capture frame",
                       bridge.HudReadyFrame());
        }

        exitCode = 1;
    }

    // 지형 준비 캡처의 결과다(준비되지 않았거나 capture 전에 끝났으면 실패).
    if (terrainReadyCapture && !bridge.TerrainReadyExitRequested()) {
        if (bridge.TerrainReadyFrame() != 0) {
            Log::Error(LogSandboxHost,
                       "The terrain was complete at frame {Ready} but the run ended before the "
                       "capture frame",
                       bridge.TerrainReadyFrame());
        }

        exitCode = 1;
    }

    // 장면 준비 캡처의 결과다(준비되지 않은 원인은 hook이 Error로 남긴다).
    if (sceneReadyCapture && !bridge.SceneReadyExitRequested()) {
        if (bridge.SceneReadyFrame() != 0 && !bridge.StreamingCellsFailed() &&
            !bridge.TextureStreamingFailed()) {
            Log::Error(LogSandboxHost,
                       "The scene content was ready at frame {Ready} but the run ended before the "
                       "capture frame",
                       bridge.SceneReadyFrame());
        }

        exitCode = 1;
    } else if (sceneReadyCapture && screenHost) {
        VolumeLightmapReport report = bridge.CapturedBricks();
        const render::VolumeLightmapStats& drawn = screenHost->Renderer().CapturedVolumeLightmap(0);
        report.bricks = drawn.bricks;
        report.cellParts = drawn.usedCellParts;
        LogVolumeLightmapReport(report);
    }

    // 텍스처 스트리밍을 움직이거나 보고하지 못했다.
    if (bridge.TextureStreamingFailed()) {
        exitCode = 1;
    }

#if SANDBOX_EDITOR_SOURCE
    // 공급 판정 캡처의 결과다(11.6절 MDS-4 — 화면은 남기고 실패를 크게 알린다).
    if (supplyCapture) {
        const ShowcaseSupplyCounts counts = showcaseSupply.Counts();
        if (!bridge.SupplyExitRequested() && showcaseSupply.IsSettled()) {
            Log::Error(LogSandboxHost,
                       "Material showcase supply settled at frame {Settled} but the run ended "
                       "at frame {Frames} before the capture frame {Capture}",
                       bridge.SupplySettledFrame(), bridge.PumpedFrames(),
                       bridge.SupplyCaptureFrame());
            exitCode = 1;
        } else if (!bridge.SupplyExitRequested()) {
            Log::Error(LogSandboxHost,
                       "Material showcase supply did not settle within {Frames} frames "
                       "({Compiling} compiling, {Loading} loading)",
                       bridge.PumpedFrames(), counts.compiling, counts.loading);
            exitCode = 1;
        } else if (counts.failed != 0) {
            Log::Error(LogSandboxHost,
                       "Material showcase supply settled with {Failed} failed material(s)",
                       counts.failed);
            exitCode = 1;
        }
    }

    if (sourceShowcase && !sourceShowcase->Finish(screenHost->Renderer())) {
        exitCode = 1;
    }

#endif
    if (levelCheck && !levelCheck->Finish(screenHost->Renderer())) {
        exitCode = 1;
    }

    return exitCode;
}

struct FirstFile {
    char name[256]{};
    bool found = false;
};

bool FindFirstFile(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& first = *static_cast<FirstFile*>(raw);
    if (entry.info.type != platform::FileType::File || entry.nameBytes >= sizeof(first.name)) {
        return true;
    }

    platform::MemoryCopy(first.name, entry.name, entry.nameBytes);
    first.found = true;
    return false;
}

#if SANDBOX_TRACE_ANALYSIS
// trace 파일에 로그 기록(Trace.LogMessage)이 남는지 확인한다(`--engine --trace=default
// --trace-file <path>`, 로깅 LG15).
bool CheckTraceLogRecords() noexcept {
    char directory[128];
    FixedStringBuilder directoryText{Span<char>(directory)};
    (void)directoryText.TryAppendFormat("rocks-sandbox-trace-{}", platform::CurrentProcessId());
    platform::FileSystem& files = platform::PhysicalFileSystem();
    (void)platform::DeleteDirectoryTree(files, directory, directoryText.ByteCount());
    if (!platform::MakeDirectoryTree(files, directory, directoryText.ByteCount())) {
        return false;
    }

    char tracePath[192];
    FixedStringBuilder traceText{Span<char>(tracePath)};
    (void)traceText.TryAppendFormat("{}/run.rtrace", directoryText.View());
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8},         {"--frames", 8},      {"2", 1},
        {"--trace=default", 15}, {"--trace-file", 12}, {tracePath, traceText.ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    bool passed = child.exited && child.code == 0;
    {
        platform::File trace;
        uint64 size = 0;
        passed = passed && trace.Open(tracePath, platform::FileOpenMode::ReadExisting) &&
                 trace.Size(size) && bytes.TryResize(static_cast<usize>(size)) &&
                 trace.ReadExact(bytes.Data(), bytes.Size()).status;
    }

    usize logs = 0;
    bool finished = false;
    if (passed) {
        TraceModel model(allocator);
        passed = static_cast<bool>(model.Build(bytes.View()));
        if (passed) {
            logs = model.Logs().Size();
            for (const TraceModelLog& log : model.Logs()) {
                finished = finished || log.message.Contains("Engine run finished",
                                                            StringComparison::CaseSensitive);
            }
        }
    }

    passed = passed && logs != 0 && finished;
    if (!passed) {
        printf("    exit %u, trace bytes %llu, log records %llu, stderr:\n%.*s\n", child.code,
               static_cast<unsigned long long>(bytes.Size()), static_cast<unsigned long long>(logs),
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    (void)platform::DeleteDirectoryTree(files, directory, directoryText.ByteCount());
    return passed;
}

#endif

// 설정 파일로 Sync 모드와 파일 기록을 켠 자식이 로그 파일에 종료 줄을 남기는지 본다.
bool CheckConfiguredFileLogging() noexcept {
    char directory[128];
    FixedStringBuilder directoryText{Span<char>(directory)};
    (void)directoryText.TryAppendFormat("rocks-sandbox-selftest-{}", platform::CurrentProcessId());
    platform::FileSystem& files = platform::PhysicalFileSystem();
    (void)platform::DeleteDirectoryTree(files, directory, directoryText.ByteCount());
    if (!platform::MakeDirectoryTree(files, directory, directoryText.ByteCount())) {
        return false;
    }

    char configPath[192];
    FixedStringBuilder configText{Span<char>(configPath)};
    (void)configText.TryAppendFormat("{}/Engine.json5", directoryText.View());
    char json[512];
    FixedStringBuilder jsonText{Span<char>(json)};
    (void)jsonText.TryAppendFormat(
        "{{\"Settings\": {{\"log.mode\": \"sync\", \"log.file.enabled\": true, "
        "\"log.file.directory\": \"{}/Logs\"}}}}\n",
        directoryText.View());
    bool passed = false;
    {
        platform::File config;
        passed = config.Open(configPath, platform::FileOpenMode::CreateAlways) &&
                 config.WriteAll(json, jsonText.ByteCount()).status && config.Close();
    }

    if (passed) {
        const platform::ProcessArgument arguments[] = {{"--engine", 8},
                                                       {"--frames", 8},
                                                       {"2", 1},
                                                       {"--config", 8},
                                                       {configPath, configText.ByteCount()}};
        static char errorText[SelfTestOutputBytes];
        const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
        char logs[192];
        FixedStringBuilder logsText{Span<char>(logs)};
        (void)logsText.TryAppendFormat("{}/Logs", directoryText.View());
        FirstFile first;
        (void)files.EnumerateDirectory(logs, logsText.ByteCount(), &FindFirstFile, &first);
        char logPath[512];
        FixedStringBuilder logPathText{Span<char>(logPath)};
        (void)logPathText.TryAppendFormat("{}/{}", logsText.View(), StringView(first.name));
        static char content[SelfTestOutputBytes];
        usize contentBytes = 0;
        platform::File log;
        if (first.found && log.Open(logPath, platform::FileOpenMode::ReadExisting)) {
            const platform::FileTransfer read = log.Read(content, sizeof(content));
            contentBytes = read.bytes;
        }

        passed = child.exited && child.code == 0 &&
                 StringView(content, contentBytes)
                     .Contains("[Info][Engine] Engine shut down", StringComparison::CaseSensitive);
        if (!passed) {
            printf("    exit %u, log file '%s' (%llu bytes), stderr:\n%.*s\n", child.code,
                   first.found ? first.name : "<none>",
                   static_cast<unsigned long long>(contentBytes),
                   static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
        }
    }

    (void)platform::DeleteDirectoryTree(files, directory, directoryText.ByteCount());
    return passed;
}

// 종료 요청 다리: 자식을 프레임 상한 없이(아주 큰 값) 띄우고 2번째 프레임에서 종료 요청 표시를
// 남기게 한다. 다리가 RequestExit로 이어 "RequestExit" 사유로 정상 종료(0)해야 한다. 순서는 프레임
// 번호로 정해진다(시간·경쟁과 무관).
bool CheckTerminationRequestBridge() noexcept {
    const platform::ProcessArgument arguments[] = {{"--engine", 8},
                                                   {"--frames", 8},
                                                   {"1000000", 7},
                                                   {"--request-termination-at-frame", 30},
                                                   {"2", 1}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    const bool passed =
        child.exited && child.code == 0 &&
        child.stderrText.Contains("frames: RequestExit", StringComparison::CaseSensitive) &&
        child.stderrText.Contains("[Info][Engine] Engine shut down",
                                  StringComparison::CaseSensitive);
    if (!passed) {
        printf("    exit %u, stderr:\n%.*s\n", child.code,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return passed;
}

// 레벨 맵: `--level=`이 쿠킹한 레벨을 주 Level로 열고 그 레벨의 PlayerStart에서 플레이어를
// 시작한다. TestContent 쿠킹이 없으면 NOT RUN(2)이다. 통과 0, 실패 1이다.
int CheckLevelMap(Allocator& allocator) noexcept {
    String root(allocator);
    if (!FindTestContentCook(root)) {
        return 2;
    }

    String assignment(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View())) {
        return 1;
    }

    constexpr StringView LevelArgument = "--level=/Game/Maps/CornellBox";
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8},
        {"--frames", 8},
        {"3", 1},
        {LevelArgument.Data(), LevelArgument.ByteCount()},
        {assignment.CStr(), assignment.View().ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    const char* const expected[] = {"[Info][Gameplay] Opened world /Game/Maps/CornellBox",
                                    "[Info][Sandbox.Game] Pawn possessed by the local player"};
    bool passed = child.exited && child.code == 0;
    for (const char* line : expected) {
        passed =
            passed && child.stderrText.Contains(StringView(line), StringComparison::CaseSensitive);
    }

    if (!passed) {
        printf("    exit %u, stderr:\n%.*s\n", child.code,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return passed ? 0 : 1;
}

// 입력 경로: 자식을 4 프레임 돌리며 2번째 PumpEvents에서 큐에 KeyDown(W)를 넣게 한다. 큐 →
// InputState → LocalPlayer 입력 소스 → PlayerController 스냅숏 → SandboxPawn 로그로 이어져야 한다
// (창 펌프가 넣는 이벤트와 같은 자리, 순서는 프레임 번호로 정해진다).
bool CheckInjectedInputReachesPawn() noexcept {
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8}, {"--frames", 8}, {"4", 1}, {"--inject-key-at-frame", 21}, {"2", 1}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    const bool passed = child.exited && child.code == 0 &&
                        child.stderrText.Contains("[Info][Sandbox.Game] Pawn received key W",
                                                  StringComparison::CaseSensitive);
    if (!passed) {
        printf("    exit %u, stderr:\n%.*s\n", child.code,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return passed;
}

// 창 수명: 창을 만들고 몇 번 펌프하고 제목을 바꾼 뒤 파괴한다(macOS Cocoa 창의 메인 스레드 호출
// 경로 — Docs/Design/MacPlatform.ko.md 7절). 창 backend가 없거나 데스크톱이 없으면 NOT
// RUN이다(돌려준 값 2). 순서는 펌프 횟수로 정한다.
int CheckWindowLifecycle(Allocator& allocator) noexcept {
    constexpr uint32 PumpCount = 3;
    platform::WindowDesc desc;
    desc.title = "Rocks Sandbox self-test";
    desc.visible = false;
    desc.width = TestWindowWidth;
    desc.height = TestWindowHeight;
    auto window = platform::Window::Create(allocator, desc);
    if (!window) {
        return window.Error() == ErrorCode::Unsupported ||
                       window.Error() == ErrorCode::DependencyFailed
                   ? 2
                   : 1;
    }

    input::InputQueue queue(allocator);
    if (!queue.TryInitialize(InputQueueCapacity)) {
        return 1;
    }

    for (uint32 pump = 0; pump < PumpCount; ++pump) {
        window.Value()->PumpEvents(queue);
        queue.Clear();
    }

    const bool titled = static_cast<bool>(window.Value()->SetTitle("Rocks Sandbox self-test 2"));
    const bool sized = window.Value()->Width() != 0 && window.Value()->Height() != 0;
    const bool handle = window.Value()->NativeHandle().window != nullptr;
    // overlong 2바이트 sequence다.
    const bool invalidTitle =
        window.Value()->SetTitle(StringView("\xC0\xAF")).Error() == ErrorCode::InvalidArgument;
    window.Value().Reset();
    return titled && sized && handle && invalidTitle ? 0 : 1;
}

// 장치 능력을 기기 특성으로 옮기면 품질 등급 요구(기기 조건)가 그 값으로 판정된다(설정 CF4 —
// Config는 Graphics를 모르고 호스트가 특성을 채운다).
bool CheckDeviceTraitsFromCaps(Allocator& allocator) noexcept {
    graphics::DeviceCaps caps;
    caps.limits.textureSize2D = 16384;
    caps.limits.colorAttachments = 8;
    caps.features.computeShaders = true;
    config::DeviceTraits traits(allocator);
    if (!AppendGraphicsDeviceTraits(caps, traits)) {
        return false;
    }

    config::DeviceCondition large(allocator);
    config::DeviceCondition huge(allocator);
    String reason(allocator);
    if (!large.trait.TryAssign(config::DeviceTraitNames::GpuTextureSize2D) ||
        !huge.trait.TryAssign(config::DeviceTraitNames::GpuTextureSize2D)) {
        return false;
    }

    large.atLeast = 8192.0;
    huge.atLeast = 32768.0;
    auto fits = config::MatchDeviceCondition(traits, large, reason);
    auto exceeds = config::MatchDeviceCondition(traits, huge, reason);
    config::DeviceTrait compute;
    return fits && fits.Value() && exceeds && !exceeds.Value() &&
           traits.Find(config::DeviceTraitNames::GpuComputeShaders, compute) &&
           compute.number == 1.0;
}

// 설정 struct를 RegisterSettings로 올리는 엔진 모듈(Collision·Physics)의 리플렉션 타입을 등록한다.
Result<void> RegisterSandboxSettingsTypes(ModuleRegistration& registration) noexcept {
    if (auto collision = RegisterCollisionTypes(registration); !collision) {
        return collision;
    }

    return RegisterPhysicsTypes(registration);
}

// Sandbox가 들어가는 시작 단계다(Docs/Design/SplashScreen 8.1절 — 엔진 밖 에셋 준비와 콘텐츠 단계가
// 없다). 창 렌더 경로를 열면 Shaders(장치·렌더 lane 시작 — 엔진 셰이더 준비, 8.3절 PG5 연결)가
// 들어간다.
constexpr splash::StartupStep SandboxStartupSteps[] = {splash::StartupStep::HostServices,
                                                       splash::StartupStep::Engine,
                                                       splash::StartupStep::FirstFrame};
constexpr splash::StartupStep SandboxRenderStartupSteps[] = {
    splash::StartupStep::HostServices, splash::StartupStep::Engine, splash::StartupStep::Shaders,
    splash::StartupStep::FirstFrame};

// 시작 단계 보정 프로필의 엔진 폴더 기준 경로·대상 이름·경로 칸 크기다(8.2절).
constexpr StringView SandboxStartupProfileRelative = "Saved/Startup/StartupProfile.json";
constexpr StringView SandboxStartupProfileTarget = SandboxProgramName;
constexpr usize SandboxStartupProfilePathBytes = 4096;

// 띄운 시작 화면과 그 진행이다. 진행은 스플래시가 뜰 때만 있다.
struct SandboxSplash {
    Optional<splash::SplashScreen> screen;
    Optional<splash::StartupProgress> startup;
};

// 엔진 부트의 TextService를 만들고 처음 언어를 고른다(Docs/Design/Localization 8.3절 "호스트
// 연결"). 고르기 로그가 엔진 로그로 가게 이 호출 동안 로그를 설치한다. 설정 값은 사용자 설정 CVar
// internationalization.culture이고(설정 시작 뒤 — 실행 중 바뀌면 따라간다, LZ3f2), 사람 없는
// 실행(창 없음, --frames·--capture가 있는 창 실행, 입력을 무시하는 실행)은 결과가 기계의 OS 언어에
// 따라 달라지지 않게 OS 언어 목록을 쓰지 않는다. 엔진 폴더를 찾지 못했으면 엔진 번역 없이
// 시작한다(Warning — 코드 기본값 실행). 개발 빌드는 번역 파일을 감시해 엔진 프레임의 설정 sync
// 지점에서 다시 게시한다(8.3절 "파일 감시와 재게시"). 쿠킹한 게임의 매니페스트가 묶은 문구를 함께
// 줘 쿠킹한 문구를 읽게 한다(7.6절 "LZ5b2c3 구현 규칙" — 고르기는 StartHostTextService). 에디터
// 에셋 소스 모드(`--editor-source`)는 쿠킹을 쓰지 않으므로 번역 파일을 읽는다.
Result<UniquePtr<TextService>> StartSandboxTextService(Allocator& allocator, LogHost& host,
                                                       const EngineHostOptions& options,
                                                       StringView engineDirectory,
                                                       config::ConfigContext& config) noexcept {
    LogInstallScope installed(host.System());
    HostTextServiceDesc desc;
    desc.engineDir = engineDirectory;
    desc.arguments = options.arguments;
    desc.cultureSettingName = CultureSettingName;
    desc.formatCultureSettingName = FormatCultureSettingName;
    desc.useOsLanguages = options.window && options.frames == 0 && options.capturePath == nullptr &&
                          !options.ignoreInput;
    desc.config = &config;
    HostCookedTexts cookedTexts;
    if (options.editorSourceProject == nullptr && !engineDirectory.IsEmpty()) {
        String cookedRoot(allocator);
        if (auto found = FindSandboxCookedRoot(engineDirectory, config, cookedRoot,
                                               desc.cookedRootConfigured);
            !found) {
            Log::Error(LogSandboxHost, "The cooked root could not be resolved ({Error})",
                       ErrorCodeName(found.Error()));
            return Result<UniquePtr<TextService>>::Failure(found.Error());
        }

        // 실패는 Open이 로그로 남겼다. 문구 없이 시작하고, 매니페스트 문제는 엔진이 막는다.
        (void)cookedTexts.Open(cookedRoot.View());
        desc.cookedTexts = cookedTexts.Files();
    }

    // 실패 원인은 StartHostTextService가 Error로 남겼다.
    return StartHostTextService(desc);
}

// 창 모드의 시작 화면을 띄운다(Docs/Design/SplashScreen 4·7·10절). 띄우지 않기로 했거나 띄우지
// 못했으면 빈 값이다(못 띄웠으면 Warning, 안 띄우는 사유는 Debug 로그). 설정은 부팅 값
// (ui.splash.*)이고, 제목이 비면 "Rocks Sandbox"다. 시작 진행(시작 작업·단계 구간)을 열어 그 상태
// 소스를 스플래시에 준다 — ProgressHub가 켜져 있지 않으면 진행 없이(막대 불확정) 띄운다. 진행
// 문구는 textContext(엔진 부트의 TextService — Docs/Design/Localization 8.3절)로 푼다.
SandboxSplash ShowSandboxSplash(Allocator& allocator, const EngineHostOptions& options,
                                StringView engineDirectory,
                                const TextContextSnapshot& textContext) noexcept {
    SandboxSplash result;
    const SplashSettingValues values = ReadSplashSettings();
    splash::SplashVisibilityInput input = splash::MakeSplashVisibilityInput();
    input.interactiveHost = true;
    input.opensMainWindow = options.window;
    input.noSplashOption = options.noSplash;
    input.settingsEnabled = values.enabled;
    input.desktop = platform::QueryDesktopSessionState();
    const splash::SplashSkipReason reason = splash::DecideSplashVisibility(input);
    // 숨긴 창(--hidden-window — 자체 검사의 자식)은 시작 화면을 띄우지 않지만 시작 진행은 잰다.
    const bool progressOnly = options.hiddenWindow && options.window;
    if (reason != splash::SplashSkipReason::None && !progressOnly) {
        Log::Debug(LogSandboxHost, "The splash screen is not shown ({Reason})",
                   splash::SplashSkipReasonName(reason));
        return result;
    }

    const StringView title =
        values.gameTitle.IsEmpty() ? StringView("Rocks Sandbox") : values.gameTitle;

    const splash::SplashTextValue texts[] = {
        {splash::SplashTextSlot::Title, title},
        {splash::SplashTextSlot::Copyright, values.gameCopyright},
    };
    splash::SplashShowDesc desc;
    desc.kind = splash::SplashKind::Game;
    desc.configuredImage = values.gameImage;
    desc.engineDirectory = engineDirectory;
    desc.texts = texts;
    desc.showTitle = values.gameShowTitle;
    desc.showProgressText = values.gameShowProgressText;
    desc.showProgressBar = values.gameShowProgressBar;
    desc.minimumDisplaySeconds = values.minimumSeconds;
    {
        const Text appTitle = Text::FromValue(title);
        splash::StartupProgressDesc startupDesc;
        startupDesc.appTitle = &appTitle;
        startupDesc.steps = options.render
                                ? Span<const splash::StartupStep>(SandboxRenderStartupSteps)
                                : Span<const splash::StartupStep>(SandboxStartupSteps);
        // 보정 프로필(Docs/Design/SplashScreen 8.2절): 프로젝트가 없는 엔진 프로그램이라 엔진
        // Saved 아래에 둔다(UE 엔진 프로그램과 같은 자리).
        char profilePath[SandboxStartupProfilePathBytes];
        FixedStringBuilder profile{Span<char>(profilePath)};
        if (!engineDirectory.IsEmpty() &&
            profile.TryAppendFormat("{}/{}", engineDirectory, SandboxStartupProfileRelative)) {
            startupDesc.profilePath = profile.View();
            startupDesc.profileTarget = SandboxStartupProfileTarget;
        } else if (!engineDirectory.IsEmpty()) {
            Log::Debug(LogSandboxHost,
                       "The startup profile path is too long; step weights are not calibrated");
        }

        if (auto begun = splash::StartupProgress::Begin(allocator, startupDesc)) {
            // 상태 소스는 SplashScreen::Show가 넘겨받아 해제한다. 띄우지 않으면 만들지 않는다.
            if (progressOnly) {
                desc.source = {};
            } else if (auto source = begun.Value().MakeSplashSource(allocator, textContext)) {
                desc.source = source.Value();
            } else {
                Log::Warning(LogSandboxHost, "The splash screen shows no startup progress: {Error}",
                             ErrorCodeName(source.Error()));
            }

            result.startup = Move(begun.Value());
        } else {
            Log::Debug(LogSandboxHost, "Startup progress is not reported: {Error}",
                       ErrorCodeName(begun.Error()));
        }
    }

    if (progressOnly) {
        if (result.startup) {
            result.startup.Value().Enter(splash::StartupStep::HostServices);
        }

        return result;
    }

    auto shown = splash::SplashScreen::Show(allocator, desc);
    if (!shown) {
        Log::Warning(LogSandboxHost, "The splash screen could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
        // 진행을 보일 곳이 없으니 시작 작업을 닫는다(끝까지 간 시작이 아니다).
        if (result.startup) {
            result.startup.Value().Finish(ProgressOutcome::Abandoned);
            result.startup = NullOpt;
        }

        return result;
    }

    result.screen = Move(shown.Value());
    if (result.startup) {
        result.startup.Value().Enter(splash::StartupStep::HostServices);
    }

    return result;
}

} // namespace

int StartSandboxSettings(HostSettings& settings, ModuleLoader& modules,
                         const EngineHostOptions& options, Span<char> engineDirectory) noexcept {
    HostSettingsOptions boot;
    boot.modules = &modules;
    // 설정 struct를 RegisterSettings로 올리는 엔진 모듈의 리플렉션 타입을 설정 문맥의 타입 등록에
    // 넣는다(HostSettings는 Config·TraceControl 타입만 스스로 넣는다). Collision 모듈의
    // CollisionSettings(Engine branch Collision 섹션, Docs/Design/CollisionData.ko.md 3절)와
    // Physics 모듈의 PhysicsSettings(Physics 섹션, Docs/Design/PhysicsModule 6.8절)다 — 없으면 모듈
    // 설정 등록이 NotFound로 실패한다.
    boot.registerModuleTypes = &RegisterSandboxSettingsTypes;
    if (auto found = FindEngineDirectory(engineDirectory); found) {
        boot.engineDir = StringView(engineDirectory.Data(), found.Value());
    } else {
        // 엔진 층 파일 없이 코드 기본값으로 돈다(설치 전이므로 비상 경로로 나간다).
        engineDirectory[0] = '\0';
        Log::Warning(LogSandboxHost,
                     "Engine/Config was not found above the executable ({Error}); engine config "
                     "files are not read",
                     ErrorCodeName(found.Error()));
    }

    if (!settings.Initialize(boot)) {
        return 1;
    }

    const bool started =
        settings.LoadFiles() &&
        (options.configPath == nullptr ||
         settings.AddFile(config::ConfigLayer::Project, "Engine", options.configPath)) &&
        settings.ApplyCommandLine(options.arguments) && settings.CompleteStartup();
    return started ? 0 : 2;
}

// 엔진 호스트 본문이다(Docs/Design/ModuleLoader 3.11절). Launch가 소유한 프로세스 모듈
// 로더(부트 모듈이 시작해 있다)로 설정(HostSettings — 모든 모듈의 RegisterSettings) → LogHost·trace
// → PostConfigInit 단계 → 엔진(엔진 단계) → 호스트 묶음 종료를 돈다. 프로세스 묶음은 Launch가
// 내린다. 멈춘 로그 출력 스레드를 포기했으면 LogHost·설정 문맥을 파괴하지 않고 정적 소멸 없이
// 끝내도록 요청한다(설정 문맥이 모듈 lease를 잡은 채 남으므로 Launch도 로더를 내리지 않는다).
int RunEngineHost(launch::ApplicationContext& context, const EngineHostOptions& options) noexcept {
    // 프로세스의 범용 할당자다(기본 BinnedAllocator — Launch가 소유한다).
    Allocator& allocator = context.DefaultAllocator();
    ModuleLoader& modules = context.Modules();
    // 1)–5) 설정 문맥과 시작 설정. 실패는 HostSettings가 진단과 함께 기록했다. 설정 문맥과
    // LogHost는 정적 저장소에 만들고 끝에서 직접 파괴한다(멈춘 출력 스레드를 포기했으면 파괴하지
    // 않고 Launch가 정적 소멸 없이 끝낸다).
    alignas(HostSettings) static unsigned char settingsStorage[sizeof(HostSettings)];
    alignas(LogHost) static unsigned char hostStorage[sizeof(LogHost)];
    HostSettings& settings = *::new (settingsStorage) HostSettings(allocator);
    struct SettingsScope {
        HostSettings* settings;
        ~SettingsScope() noexcept {
            if (settings != nullptr) {
                settings->~HostSettings();
            }
        }
    } settingsScope{&settings};
    char engineDirectoryText[SandboxEngineDirectoryBytes] = {};
    if (const int failed =
            StartSandboxSettings(settings, modules, options, Span<char>(engineDirectoryText));
        failed != 0) {
        return failed;
    }

    const StringView engineDirectory(engineDirectoryText);

    // 6) 로그. log.mode·log.file.* 는 5)에서 고정됐다. 접근 위반·치명 신호 때 마지막 로그는
    // Launch가 설치한 크래시 수집기의 종료 콜백이 flush한다.
    LogHost& host = *::new (hostStorage) LogHost(allocator);
    struct HostScope {
        LogHost* host;
        ~HostScope() noexcept {
            if (host != nullptr) {
                host->~LogHost();
            }
        }
    } hostScope{&host};
    if (!host.Start(LogSystemConfig::ForEngineHost(), &settings.Context(), SandboxProgramName)) {
        Log::Error(LogSandboxHost, "The log system could not start");
        return 1;
    }

    // 6b) 실행 중 언어(Docs/Design/Localization 8.3절 "호스트 연결"): 설정·로그 뒤, 시작 화면 전에
    // 만든다. 만들 수 없으면(명령줄 --culture= 값을 쓸 수 없음, catalog 문제) 시작 실패다.
    Result<UniquePtr<TextService>> textService =
        StartSandboxTextService(allocator, host, options, engineDirectory, settings.Context());
    int exitCode = textService ? 0 : 1;
    if (textService) {
        LogInstallScope installed(host.System());
        // Run 맨 앞의 원문 공급자를 이 범위 동안 덮는다(서비스보다 먼저 닫힌다).
        const TextContextProviderScope textInstalled(textService.Value().Get());
        (void)host.System().SetThreadName("GameThread");
        (void)host.Watch(settings.Context());
        // 개발 빌드는 설정 파일을 감시해 프레임 sync 지점에서 다시 읽는다(출시 규칙이면 Unsupported
        // — 기록하지 않는다).
        (void)settings.StartHotReload();
        // 시작 화면(Docs/Design/SplashScreen 10.3절): 설정·로그 뒤, trace·호스트 단계 모듈·엔진
        // 전에 띄우고 주 창 첫 프레임 뒤 숨긴다(HostLoopBridge). 띄우지 못해도 시작은 계속한다.
        // 엔진이 일찍 끝나면 이 범위가 끝날 때 숨긴다.
        // 진행 중계(Docs/Design/ProgressReporting 7.1절)를 켠다. 스플래시보다 먼저 켜고 나중에
        // 끈다.
        const bool progressReady = static_cast<bool>(ProgressHub::Get().Initialize(allocator, {}));
        struct ProgressScopeExit {
            bool ready;
            ~ProgressScopeExit() noexcept {
                if (ready) {
                    ProgressHub::Get().Shutdown();
                }
            }
        } progressExit{progressReady};
        SandboxSplash shownSplash =
            ShowSandboxSplash(allocator, options, engineDirectory, textService.Value()->Acquire());
        splash::SplashScreen* splashScreen =
            shownSplash.screen ? &shownSplash.screen.Value() : nullptr;
        splash::StartupProgress* startup =
            shownSplash.startup ? &shownSplash.startup.Value() : nullptr;
        // 7) trace 세션(trace.* 설정 — 5)에서 고정됐다)·콘솔 명령·--trace. 세션을 열지 못해도
        // 엔진은 돈다.
        TraceSession trace;
        auto captureSettings = trace_control::ReadTraceCaptureSettings(settings.Context());
        TraceSessionSettings traceSettings = trace_control::MakeTraceSessionSettings(
            captureSettings ? captureSettings.Value() : trace_control::TraceCaptureSettings{},
            allocator);
        if (auto started = trace.Start(traceSettings); !started) {
            Log::Warning(LogSandboxHost, "Trace capture could not start: {Error}",
                         ErrorCodeName(started.Error()));
        }

        // 로그를 trace 채널 "log"로도 보낸다(채널이 꺼져 있으면 sink 비용은 분기 하나). 순서: trace
        // 시작 → AddSink … 엔진 정리 → LogSystem::Flush → RemoveSink → trace 정지.
        TraceLogSink traceLog;
        const bool traceLogAdded = trace.IsRunning() && host.System().AddSink(traceLog);
        {
            trace_control::TraceController control(allocator, trace, settings.Context());
            if (trace.IsRunning()) {
                (void)control.RegisterConsoleCommands();
                (void)control.ApplyCommandLine(options.arguments);
                if (options.traceFile != nullptr) {
                    // 크래시 메타데이터 associatedFiles.traceFile에 남긴다(설계 LC6).
                    const StringView traceFile(options.traceFile);
                    if (control.OpenFile(traceFile)) {
                        (void)platform::SetCrashAnnotation(platform::CrashAnnotation::TraceFile,
                                                           traceFile.Data(), traceFile.ByteCount());
                    }
                }
            }

            // 8) 호스트 서비스 등록(3.12절 — 로그·설정 문맥·실행 중인 trace 세션) → 호스트 단계
            // 모듈(UE PostConfigInit) → 엔진 루프(프레임마다 sync 지점) → 호스트 묶음 종료(trace·
            // LogHost가 아직 살아 있을 때 — 3.7절) → 서비스 떼기.
            HostServices& services = modules.Services();
            RegisterHostService(services, host.System());
            RegisterHostService(services, settings.Context());
            if (trace.IsRunning()) {
                RegisterHostService(services, trace);
            }

            // 외부 SDK 플러그인(NvidiaDlssUpscaler 등 — Renderer 50.7절 UP3a2·UP3c)이 Startup에서
            // Vulkan 확장 요청과 업스케일러 공장을 넣는 등록부다. 장치·렌더러가 RunEngine에서
            // 찾는다.
            graphics::VulkanExtensionRequests vulkanExtensions;
            render::TemporalUpscalerRegistry temporalUpscalers;
            render::PathTracingDenoiserRegistry pathTracingDenoisers;
            RegisterHostService(services, vulkanExtensions);
            RegisterHostService(services, temporalUpscalers);
            RegisterHostService(services, pathTracingDenoisers);

            // 엔진 셰이더 호스트(Docs/Design/RenderBase 9.12절): Sandbox 타입·원문 디렉터리를 넣고
            // 등록부와 함께 서비스로 올린다. 모듈이 Startup에서 엔진 셰이더 타입·공급자를 넣는다.
            // 실패하면 Error를 남기고 모듈은 등록부 없이 시작한다.
            (void)shaders::AttachHost(modules, shaders::SandboxShaderScope::Engine);

            ModuleLoadReport hostModules;
            {
                ModuleStartProgress moduleProgress(modules, allocator);
                hostModules = modules.StartPhase(LoadingPhase::PostConfigInit);
            }

            if (hostModules.IsOk()) {
                exitCode = RunEngine(allocator, options, settings.Context(), modules,
                                     engineDirectory, splashScreen, startup);
            } else {
                Log::Error(LogSandboxHost,
                           "Host module {Module} failed to start ({Code}) at {Stage}: {Message}",
                           StringView(hostModules.failed), ModuleLoadCodeName(hostModules.code),
                           StringView(hostModules.stage), StringView(hostModules.message));
                exitCode = 1;
            }

            // 주 창으로 넘기기 전에 엔진이 끝났으면(시작 중 창 닫기·짧은 --frames·실패) 시작 작업을
            // 결과대로 닫는다. 넘겼으면 이미 끝나 아무 일도 하지 않는다.
            if (startup != nullptr) {
                startup->Finish(exitCode == 0 ? ProgressOutcome::Abandoned
                                              : ProgressOutcome::Failed);
            }

            modules.ShutdownGroup(ModuleGroup::Host);
            (void)services.Unregister(pathTracingDenoisers);
            (void)services.Unregister(temporalUpscalers);
            (void)services.Unregister(vulkanExtensions);
            shaders::DetachHost(modules);
            (void)services.Unregister(trace);
            (void)services.Unregister(settings.Context());
            (void)services.Unregister(host.System());
            // 출력 스레드에 남은 기록이 trace에 닿게 한 뒤 sink를 뺀다(trace 출력이 닫히기 전에).
            if (traceLogAdded) {
                (void)host.System().Flush(TraceLogFlushTimeoutMilliseconds);
                (void)host.System().RemoveSink(traceLog);
            }
        }

        trace.Stop();
    }

    host.Stop();
    if (host.WriterAbandoned()) {
        // 멈춘 sink에 걸린 출력 스레드가 남았다. LogHost·설정 문맥·전역 소멸자·CRT 종료 처리를
        // 돌리면 그 스레드와 겹칠 수 있으므로 파괴하지 않고, Launch가 크래시 수집을 정상 종료로 뗀
        // 뒤 정적 소멸 없이 끝낸다(LogHost::Stop 설명).
        hostScope.host = nullptr;
        settingsScope.settings = nullptr;
        context.RequestExitWithoutStaticTeardown();
    }

    return exitCode;
}

// 시작 화면 Shaders 단계(SplashScreen 8.3절 PG5 연결): 창 엔진 실행을 OpenGL ES로 띄운다(Windows
// 쿠킹 프로필에 없는 형식이라 Development 공급자가 만든다 — 너겟 적중도 job으로 센다). 자식이
// 남기는 "Startup shader preparation reported N of M"이 N = M > 0이어야 한다. 그 쿠킹에는 이 형식의
// 머티리얼도 없으므로 월드를 그리지 않는다(`--hud-only` — 기본 머티리얼의 묶음이 없으면 Fatal이다).
// 스플래시를 띄울 수 없는 데스크톱(세션 끊김)이면 판정 불가다. 반환: 0 통과, 1 실패, 2 판정 불가.
uint32 CheckStartupShaderStep() noexcept {
    if (!SelfTestRunsScreenGraphics("opengl")) {
        printf("    opengl is not the selected device\n");
        return 2;
    }

    if (platform::QueryDesktopSessionState() == platform::DesktopSessionState::Disconnected) {
        return 2;
    }

    const platform::ProcessArgument arguments[] = {{"--engine", 8},           {"--window", 8},
                                                   {"--frames", 8},           {"3", 1},
                                                   {"--graphics=opengl", 17}, {"--hud-only", 10}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    constexpr StringView Marker = "Startup shader preparation reported ";
    uint64 finished = 0;
    uint64 added = 0;
    bool found = false;
    // 줄 꼴: "<Marker><끝남> of <전체> shader job(s)".
    StringView ignored;
    StringView after;
    if (child.stderrText.Split(Marker, ignored, after, StringComparison::CaseSensitive)) {
        StringView left;
        StringView rest;
        StringView right;
        StringView tail;
        if (after.Split(" of ", left, rest, StringComparison::CaseSensitive) &&
            rest.Split(" ", right, tail, StringComparison::CaseSensitive)) {
            auto parsedLeft = TryParseUInt64(left);
            auto parsedRight = TryParseUInt64(right);
            found = parsedLeft && parsedRight;
            finished = parsedLeft ? parsedLeft.Value() : 0;
            added = parsedRight ? parsedRight.Value() : 0;
        }
    }

    // 렌더 경로를 열지 못한 기기(OpenGL ES 장치·lane 실패)는 판정 불가다 — 그때 자식은 0 / 0을
    // 남긴다.
    const bool rendered =
        child.stderrText.Contains("Screen rendering started", StringComparison::CaseSensitive);
    if (child.exited && child.code == 0 && !rendered) {
        printf("    the window run did not start screen rendering; the Shaders step is not "
               "judged\n");
        return 2;
    }

    const bool passed = child.exited && child.code == 0 && found && added != 0 && finished == added;
    if (!passed) {
        printf("    exit %u, shader preparation %s (%llu of %llu), stderr:\n%.*s\n", child.code,
               found ? "reported" : "not reported", static_cast<unsigned long long>(finished),
               static_cast<unsigned long long>(added),
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return passed ? 0u : 1u;
}

// 화면 비교 기준이다(RenderBase 8절 — backend 사이·기준 영상 대조): 채널 ±8, 어긋난 픽셀 2% 이하.
constexpr uint32 WorldScreenChannelTolerance = 8;
constexpr double WorldScreenMaxMismatchRatio = 0.02;
// 설정(화면 비율, anti-aliasing 방식)이 실제로 적용됐는지 보는 기준이다. 바꾸기 전과 채널 차이가
// WorldScreenChangedTolerance를 넘는 픽셀이 적어도 WorldScreenMinChangedRatio만큼 있어야 한다. 위의
// 허용치(8)로는 재지 않는다: TAA와 TSR은 둘 다 기준에 가까워 그만큼 다른 픽셀이 0.008%뿐이다.
// byte가 다른지로도 재지 않는다: 같은 설정이라도 장면이 준비된 프레임 번호가 다르면 픽셀의 3%까지
// 1–2만큼 다르다. 측정(Metal, 부하를 주고 되풀이): 같은 설정은 0.0122% 이하, TAA와 TSR은 0.14%,
// 150%는 0.21%다.
constexpr uint32 WorldScreenChangedTolerance = 2;
constexpr double WorldScreenMinChangedRatio = 0.0004;
// 장면 내용이 준비된 프레임을 0으로 세어 찍는 프레임과, 준비를 기다리는 상한 프레임이다.
constexpr uint32 WorldScreenFrame = 58;
constexpr uint32 WorldScreenFrameLimit = 3600;
// cut 잔상 0 대조의 어긋난 픽셀 비율 상한(같은 화면 — cut 프레임 preExposure 차이의 half 오차만
// 허용, 측정 0%)과 cut 뒤 capture까지의 최소 프레임 수다.
constexpr double WorldScreenExactMismatchRatio = 0.0001;
constexpr uint64 WorldScreenFramesAfterCut = 2;
static_assert(screen::ScreenPathCutFrame + WorldScreenFramesAfterCut <= WorldScreenFrame,
              "the camera path cut must happen frames before the world screen capture");

// 모든 pixel이 첫 pixel과 byte까지 같은가를 준다(빈 영상은 true).
bool IsSingleColor(const raster::RasterImage& image) noexcept {
    const usize count = static_cast<usize>(image.width) * image.height;
    const usize pixelBytes = count == 0 ? 0 : image.pixels.Size() / count;
    for (usize offset = pixelBytes; offset < pixelBytes * count; ++offset) {
        if (image.pixels[offset] != image.pixels[offset - pixelBytes]) {
            return false;
        }
    }

    return true;
}

// 크기가 같은 두 RGBA8 이미지의 픽셀 하나가 어긋났는지(RGB 채널 차이 > tolerance)다.
bool IsPixelMismatched(const raster::RasterImage& left, const raster::RasterImage& right,
                       usize pixel, uint32 tolerance = WorldScreenChannelTolerance) noexcept {
    for (usize channel = 0; channel < 3; ++channel) {
        const int32 a = left.pixels[pixel * 4 + channel];
        const int32 b = right.pixels[pixel * 4 + channel];
        if (static_cast<uint32>(a > b ? a - b : b - a) > tolerance) {
            return true;
        }
    }

    return false;
}

// 두 RGBA8 이미지의 어긋난 픽셀 비율(RGB 채널 차이 > tolerance)이다. 크기가 다르면 1이다.
double MismatchRatio(const raster::RasterImage& left, const raster::RasterImage& right,
                     uint32 tolerance = WorldScreenChannelTolerance) noexcept {
    if (left.width != right.width || left.height != right.height || left.width == 0) {
        return 1.0;
    }

    usize mismatched = 0;
    const usize pixels = usize{left.width} * left.height;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        mismatched += IsPixelMismatched(left, right, pixel, tolerance) ? 1u : 0u;
    }

    return static_cast<double>(mismatched) / static_cast<double>(pixels);
}

// 게임 월드 화면 시험이다(Docs/Design/Renderer 23.7절 RS0b4e): TestContent 쿠킹으로 backend마다
// 아래의 D3D12는 Windows의 이름이다. 다른 플랫폼에서는 그 자리에 기준 backend(macOS는 Metal)를
// 쓴다. 창 엔진을 자식으로 돌려 화면을 capture하고 (가) D3D12와 다른 backend가 같은 기준(±8·2%)
// 안이고 (나) D3D12가 기준 영상(TestContent/Reference/WorldScene.png — 사람 확인)과 같은 기준
// 안인지 본다. (다) 화면 비율(29.8절 RS6c): render.screen_percentage 50·150을 Forward+·Deferred로
// 찍어 두 경로가 같은 기준 안이고 출력 크기가 창 크기(첫 capture)와 같은지, 창 크기를 바꾼
// 뒤(--resize-at-frame) 50%를 두 경로로 찍어 같은지·크기가 바뀌었는지 본다. (라)
// TAA(render.anti_aliasing.method 2 — 기본은 TSR이다)와 TAA Main(29.9절 RS6d2 —
// render.temporal_aa.upsampling 0): TAA는 TSR과, Main은 TAA의 같은 비율 캡처와 다르고 두 경로가
// 같다. (마) 카메라 시퀀스(29.9절 RS6d3 — --camera-path): rotate·fast는 정지와 다르고 두 경로가
// 같으며, cut 뒤 화면은 cut-reference와 같다(cut 잔상 0). 쿠킹이 없으면 NOT RUN(2), Vulkan 장치를
// 만들지 못하면 그 backend만 NOT RUN이다(만든 뒤의 실패는 실패로 센다). 실패 수(0·1)를 돌려준다.
uint32 CheckWorldScreen() noexcept {
    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: world screen (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    String assignment(allocator);
    String reference(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View()) ||
        !reference.TryAppend(root.View()) ||
        !reference.TryAppend("/../../../Reference/WorldScene.png")) {
        return 1;
    }

    // 첫 항목(기준 backend의 Forward+)이 기준 영상과 대조한다. 나머지는 compareTo 항목과
    // 대조하고(그 항목이 찍히지 않았으면 NOT RUN — NoCompare는 첫 항목과 같은 크기면 첫 항목과
    // 달라야 한다: 화면 비율이 적용됐다는 증거다), sameSizeAsFirst면 크기가 첫 항목과 같아야,
    // 아니면 달라야 한다. settings는 더하는 설정 인자다(D3D12 Deferred — Renderer 28.6절 RS5e 두
    // 경로 대조, 화면 비율 — 29.8절 RS6c). resize는 --resize-at-frame 1이다.
    struct Backend {
        const char* name;
        const char* argument;
        bool optional;
        const char* settings[4];
        usize compareTo;
        bool sameSizeAsFirst;
        bool resize;
        // 이 항목과 적어도 WorldScreenMinChangedRatio만큼 달라야 한다(설정이 실제로
        // 적용됐다는 증거 — 없으면 Max).
        usize differFrom = NumericLimits<usize>::Max();
        // 자식 stderr에 있어야 하는 줄(카메라 경로 cut이 장면 view에 들어갔다 — null이면 없음)이다.
        const char* requiredLog = nullptr;
        // 대조 기준으로만 찍는다(compareTo 대조 없음 — 다른 항목이 이것과 대조한다).
        bool referenceOnly = false;
        // compareTo 대조를 WorldScreenExactMismatchRatio로 한다(cut 잔상 0 — 같은 화면이어야 한다).
        bool exact = false;
    };
    constexpr usize NoCompare = NumericLimits<usize>::Max();
    Backend backends[] = {
        {"d3d12", "--graphics=d3d12", false, {nullptr, nullptr, nullptr}, 0, true, false},
        {"d3d12-deferred",
         "--graphics=d3d12",
         false,
         {"--set=render.path=1", nullptr, nullptr},
         0,
         true,
         false},
        {"d3d11", "--graphics=d3d11", false, {nullptr, nullptr, nullptr}, 0, true, false},
        {"vulkan", "--graphics=vulkan", true, {nullptr, nullptr, nullptr}, 0, true, false},
        {"d3d12-sp50",
         "--graphics=d3d12",
         false,
         {"--set=render.screen_percentage=50", nullptr, nullptr},
         NoCompare,
         true,
         false},
        {"d3d12-sp50-deferred",
         "--graphics=d3d12",
         false,
         {"--set=render.screen_percentage=50", "--set=render.path=1", nullptr},
         4,
         true,
         false},
        {"d3d12-sp150",
         "--graphics=d3d12",
         false,
         {"--set=render.screen_percentage=150", nullptr, nullptr},
         NoCompare,
         true,
         false},
        {"d3d12-sp150-deferred",
         "--graphics=d3d12",
         false,
         {"--set=render.screen_percentage=150", "--set=render.path=1", nullptr},
         6,
         true,
         false},
        {"d3d12-resize-sp50",
         "--graphics=d3d12",
         false,
         {"--set=render.screen_percentage=50", nullptr, nullptr},
         NoCompare,
         false,
         true},
        {"d3d12-resize-sp50-deferred",
         "--graphics=d3d12",
         false,
         {"--set=render.screen_percentage=50", "--set=render.path=1", nullptr},
         8,
         false,
         true},
        // TAA(render.anti_aliasing.method 2)다. 100%는 기본인 TSR(d3d12)과, 50%는 TSR
        // 50%(d3d12-sp50)와 달라야 한다.
        {"d3d12-taa",
         "--graphics=d3d12",
         false,
         {"--set=render.anti_aliasing.method=2", nullptr, nullptr},
         NoCompare,
         true,
         false},
        {"d3d12-taa-sp50",
         "--graphics=d3d12",
         false,
         {"--set=render.anti_aliasing.method=2", "--set=render.screen_percentage=50", nullptr},
         NoCompare,
         true,
         false,
         4},
        // TAA Main(29.9절 RS6d2 — render.temporal_aa.upsampling 0): 100%는 d3d12-taa와, 50%는
        // d3d12-taa-sp50과 달라야 하고(설정이 view에 닿았다는 증거) 각각 두 경로가 같다.
        {"d3d12-taa-main",
         "--graphics=d3d12",
         false,
         {"--set=render.anti_aliasing.method=2", "--set=render.temporal_aa.upsampling=0"},
         NoCompare,
         true,
         false,
         10},
        {"d3d12-taa-main-deferred",
         "--graphics=d3d12",
         false,
         {"--set=render.anti_aliasing.method=2", "--set=render.temporal_aa.upsampling=0",
          "--set=render.path=1"},
         12,
         true,
         false},
        {"d3d12-taa-main-sp50",
         "--graphics=d3d12",
         false,
         {"--set=render.anti_aliasing.method=2", "--set=render.temporal_aa.upsampling=0",
          "--set=render.screen_percentage=50"},
         NoCompare,
         true,
         false,
         11},
        {"d3d12-taa-main-sp50-deferred",
         "--graphics=d3d12",
         false,
         {"--set=render.anti_aliasing.method=2", "--set=render.temporal_aa.upsampling=0",
          "--set=render.screen_percentage=50", "--set=render.path=1"},
         14,
         true,
         false},
        // TAA 카메라 시퀀스(29.9절 RS6d3 — --camera-path): rotate·fast는 정지 d3d12와 달라야
        // 하고(카메라가 움직였다) 두 경로가 같다. cut-reference(늘 정지 카메라, 56번째 view cut)는
        // 기준이고 두 경로가 같다. cut(56 전 yaw + 60°)은 cut 뒤가 cut-reference와 같은 화면이어야
        // 한다(cut 잔상 0 — exact). cut 항목은 모두 cut이 장면 view에 들어갔다는 로그를 요구한다.
        {"d3d12-rotate",
         "--graphics=d3d12",
         false,
         {"--camera-path", "rotate", nullptr},
         NoCompare,
         true,
         false},
        {"d3d12-rotate-deferred",
         "--graphics=d3d12",
         false,
         {"--camera-path", "rotate", "--set=render.path=1"},
         16,
         true,
         false},
        {"d3d12-fast",
         "--graphics=d3d12",
         false,
         {"--camera-path", "fast", nullptr},
         NoCompare,
         true,
         false},
        {"d3d12-fast-deferred",
         "--graphics=d3d12",
         false,
         {"--camera-path", "fast", "--set=render.path=1"},
         18,
         true,
         false},
        {"d3d12-cut-reference",
         "--graphics=d3d12",
         false,
         {"--camera-path", "cut-reference", nullptr},
         NoCompare,
         true,
         false,
         NoCompare,
         screen::ScreenPathCutLog,
         true,
         false},
        {"d3d12-cut-reference-deferred",
         "--graphics=d3d12",
         false,
         {"--camera-path", "cut-reference", "--set=render.path=1"},
         20,
         true,
         false,
         NoCompare,
         screen::ScreenPathCutLog,
         false,
         false},
        {"d3d12-cut",
         "--graphics=d3d12",
         false,
         {"--camera-path", "cut", nullptr},
         20,
         true,
         false,
         NoCompare,
         screen::ScreenPathCutLog,
         false,
         true},
        {"d3d12-cut-deferred",
         "--graphics=d3d12",
         false,
         {"--camera-path", "cut", "--set=render.path=1"},
         22,
         true,
         false,
         NoCompare,
         screen::ScreenPathCutLog,
         false,
         false}};
    constexpr usize BackendCount = sizeof(backends) / sizeof(backends[0]);
    // 목록은 Windows의 이름이다. d3d12 자리는 이 플랫폼의 기준 backend로 찍는다.
    ListedScreenRun runs[BackendCount];
    for (usize index = 0; index < BackendCount; ++index) {
        runs[index] = ResolveListedScreenRun(backends[index].name, backends[index].argument);
        backends[index].name = runs[index].name;
        backends[index].argument = runs[index].graphics;
    }

    const char* const mainName = backends[0].name;
    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", WorldScreenFrameLimit);
    char captureFrames[24];
    FixedStringBuilder captureFramesText{Span<char>(captureFrames)};
    (void)captureFramesText.TryAppendFormat("{}", WorldScreenFrame);
    raster::DecodeResult first(allocator);
    // 찍힌 capture 경로다(compareTo 대조 — 없으면 빈 문자열).
    Array<String> captured(allocator);
    if (!captured.TryReserve(BackendCount)) {
        return 1;
    }

    uint32 failures = 0;
    for (usize index = 0; index < BackendCount; ++index) {
        const Backend& backend = backends[index];
        if (!captured.TryEmplaceBack(allocator)) {
            return 1;
        }

        if (runs[index].skipReason != nullptr) {
            printf("  [NOT RUN] engine host: world screen %s (%s)\n", backend.name,
                   runs[index].skipReason);
            continue;
        }

        String capture(allocator);
        if (!capture.TryAppend(root.View()) || !capture.TryAppend("/../../WorldScreen-") ||
            !capture.TryAppend(StringView(backend.name)) || !capture.TryAppend(".png")) {
            return 1;
        }

        const platform::ProcessArgument fixedArguments[] = {
            {"--engine", 8},
            {"--window", 8},
            // 프레임마다 1/60초로 센다(자동 노출 적응·카메라 경로가 기계 속도와 상관없이 같다).
            {"--fixed-frame-delta", 19},
            {"--no-splash", 11},
            {"--frames", 8},
            {frames, framesText.ByteCount()},
            {backend.argument, StringView(backend.argument).ByteCount()},
            {"--capture", 9},
            {capture.CStr(), capture.View().ByteCount()},
            // 비동기로 읽는 장면이 다 준비된 뒤부터 센다(부하에 따라 읽는 프레임 수가 달라도 같은
            // 화면이다).
            {"--capture-after-scene-ready", 27},
            {captureFrames, captureFramesText.ByteCount()},
            {assignment.CStr(), assignment.View().ByteCount()}};
        constexpr usize FixedArgumentCount = sizeof(fixedArguments) / sizeof(fixedArguments[0]);
        // 더하는 인자: 설정 칸 전부와 --resize-at-frame 1이다.
        constexpr usize ResizeArgumentCount = 2;
        constexpr usize MaxArgumentCount = FixedArgumentCount +
                                           sizeof(Backend::settings) / sizeof(const char*) +
                                           ResizeArgumentCount;
        platform::ProcessArgument arguments[MaxArgumentCount] = {};
        usize argumentCount = 0;
        for (const platform::ProcessArgument& argument : fixedArguments) {
            arguments[argumentCount++] = argument;
        }

        for (const char* setting : backend.settings) {
            if (setting != nullptr) {
                arguments[argumentCount++] = {setting, StringView(setting).ByteCount()};
            }
        }

        if (backend.resize) {
            arguments[argumentCount++] = {"--resize-at-frame", 17};
            arguments[argumentCount++] = {"1", 1};
        }

        static char errorText[SelfTestOutputBytes];
        const ChildRun child =
            RunChild(Span<const platform::ProcessArgument>(arguments, argumentCount), errorText,
                     sizeof(errorText));
        raster::DecodeResult decoded(allocator);
        const bool wasCaptured =
            child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), decoded);
        if (!wasCaptured) {
            // 장치를 만들기까지 했으면 backend가 없는 것이 아니라 도는 중에 실패한 것이다(장치 손실
            // 등) — 감추지 않고 실패로 센다.
            if (backend.optional && !child.stderrText.Contains("Created Vulkan device on",
                                                               StringComparison::CaseSensitive)) {
                printf("  [NOT RUN] engine host: world screen %s (the backend did not run)\n",
                       backend.name);
                continue;
            }

            printf("  [FAIL] engine host: world screen %s capture (exit %u)\n%.*s\n", backend.name,
                   child.code, static_cast<int>(child.stderrText.ByteCount()),
                   child.stderrText.Data());
            ++failures;
            continue;
        }

        // 장면이 그려진 화면은 한 색일 수 없다. 여기서 막지 않으면 기준 화면이 깨졌을 때 뒤의
        // 멀쩡한 화면이 실패로 나오고, 깨진 실행의 로그는 버려진다.
        if (IsSingleColor(decoded.image)) {
            printf("  [FAIL] engine host: world screen %s is one flat color\n%.*s\n", backend.name,
                   static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
            ++failures;
            continue;
        }

        (void)captured[index].TryAppend(capture.View());
        if (backend.requiredLog != nullptr &&
            !child.stderrText.Contains(StringView(backend.requiredLog),
                                       StringComparison::CaseSensitive)) {
            printf("  [FAIL] engine host: world screen %s has no \"%s\" line (the scene was not "
                   "ready by the camera path cut frame)\n",
                   backend.name, backend.requiredLog);
            ++failures;
            continue;
        }

        if (backend.differFrom != NumericLimits<usize>::Max()) {
            raster::DecodeResult other(allocator);
            if (captured[backend.differFrom].IsEmpty() ||
                !LoadPng(allocator, captured[backend.differFrom].CStr(), other)) {
                printf("  [NOT RUN] engine host: world screen %s difference (%s was not "
                       "captured)\n",
                       backend.name, backends[backend.differFrom].name);
            } else {
                const double ratio =
                    MismatchRatio(decoded.image, other.image, WorldScreenChangedTolerance);
                const bool differs = ratio >= WorldScreenMinChangedRatio;
                printf("  [%s] engine host: world screen %s differs from %s (%.4f%% changed "
                       "pixels)\n",
                       differs ? "PASS" : "FAIL", backend.name, backends[backend.differFrom].name,
                       ratio * 100.0);
                failures += differs ? 0u : 1u;
            }
        }

        if (index == 0) {
            first.image.width = decoded.image.width;
            first.image.height = decoded.image.height;
            first.image.format = decoded.image.format;
            (void)first.image.pixels.TryAppend(decoded.image.pixels.View());
            raster::DecodeResult expected(allocator);
            if (!LoadPng(allocator, reference.CStr(), expected)) {
                printf("  [NOT RUN] engine host: world screen reference image (missing — make it "
                       "with --capture on D3D12 and confirm it)\n");
            } else {
                const double ratio = MismatchRatio(decoded.image, expected.image);
                const bool same = ratio <= WorldScreenMaxMismatchRatio;
                printf("  [%s] engine host: world screen %s matches the reference image "
                       "(%.4f%% differing pixels)\n",
                       same ? "PASS" : "FAIL", mainName, ratio * 100.0);
                failures += same ? 0u : 1u;
            }

            continue;
        }

        // 나머지 대조는 모두 첫 항목의 크기·영상을 쓴다.
        if (first.image.width == 0) {
            printf("  [NOT RUN] engine host: world screen %s (%s was not captured)\n", backend.name,
                   mainName);
            continue;
        }

        // 출력 크기 = 창 크기(화면 비율과 무관 — 29.8절), resize 뒤에는 다른 크기다.
        const bool sameSize =
            decoded.image.width == first.image.width && decoded.image.height == first.image.height;
        if (sameSize != backend.sameSizeAsFirst) {
            printf("  [FAIL] engine host: world screen %s is %ux%u (%s %ux%u, expected %s)\n",
                   backend.name, decoded.image.width, decoded.image.height, mainName,
                   first.image.width, first.image.height,
                   backend.sameSizeAsFirst ? "the same" : "a different size");
            ++failures;
            continue;
        }

        if (backend.referenceOnly) {
            printf("  [PASS] engine host: world screen %s is captured as a comparison reference\n",
                   backend.name);
            continue;
        }

        if (backend.compareTo == NoCompare) {
            if (!sameSize) {
                printf("  [PASS] engine host: world screen %s is %ux%u\n", backend.name,
                       decoded.image.width, decoded.image.height);
                continue;
            }

            const double ratio =
                MismatchRatio(decoded.image, first.image, WorldScreenChangedTolerance);
            const bool scaled = ratio >= WorldScreenMinChangedRatio;
            printf("  [%s] engine host: world screen %s is %ux%u and differs from %s "
                   "(%.4f%% changed pixels)\n",
                   scaled ? "PASS" : "FAIL", backend.name, decoded.image.width,
                   decoded.image.height, mainName, ratio * 100.0);
            failures += scaled ? 0u : 1u;
            continue;
        }

        const Backend& against = backends[backend.compareTo];
        if (backend.compareTo == 0) {
            const double ratio = MismatchRatio(decoded.image, first.image);
            const bool same = ratio <= WorldScreenMaxMismatchRatio;
            printf("  [%s] engine host: world screen %s matches %s (%.4f%% differing pixels)\n",
                   same ? "PASS" : "FAIL", backend.name, mainName, ratio * 100.0);
            failures += same ? 0u : 1u;
            continue;
        }

        raster::DecodeResult expected(allocator);
        if (captured[backend.compareTo].IsEmpty() ||
            !LoadPng(allocator, captured[backend.compareTo].CStr(), expected)) {
            printf("  [NOT RUN] engine host: world screen %s (%s was not captured)\n", backend.name,
                   against.name);
            continue;
        }

        const double ratio = MismatchRatio(decoded.image, expected.image);
        const double limit =
            backend.exact ? WorldScreenExactMismatchRatio : WorldScreenMaxMismatchRatio;
        const bool same = ratio <= limit;
        printf("  [%s] engine host: world screen %s matches %s%s (%.4f%% differing pixels)\n",
               same ? "PASS" : "FAIL", backend.name, against.name, backend.exact ? " exactly" : "",
               ratio * 100.0);
        failures += same ? 0u : 1u;
    }

    return failures != 0 ? 1u : 0u;
}

// 스트리밍 Cornell box 화면 시험의 값이다(Docs/Design/Ignis 14.17.9절).
// 자동 노출이 다시 가라앉을 만큼 기다린다.
constexpr uint32 StreamedCornellFrame = 240;
// 어느 채널이든 이보다 밝으면 상자 화소다. 상자 밖은 늘 검다.
constexpr uint8 StreamedCornellDark = 8;
constexpr double StreamedCornellMinBoxRatio = 0.3;
constexpr double StreamedCornellMaxEmptyRatio = 0.001;

// 검지 않은 화소의 수다.
usize CountBoxPixels(const raster::RasterImage& image) noexcept {
    usize count = 0;
    const usize pixels = static_cast<usize>(image.width) * image.height;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const uint8* color = image.pixels.Data() + pixel * 4;
        count += color[0] > StreamedCornellDark || color[1] > StreamedCornellDark ||
                         color[2] > StreamedCornellDark
                     ? 1u
                     : 0u;
    }

    return count;
}

// 볼륨 표본을 켠 화면에서 구가 차지하는 비율이다(측정 1.62%). 구가 화면 전체의 밝기를 바꾸면 모든
// 화소가 구로 세어져 뒤의 판정이 느슨해지므로 위도 막는다.
constexpr double StreamedCornellMinSampleRatio = 0.01;
constexpr double StreamedCornellMaxSampleRatio = 0.04;
// 셀을 내린 뒤에도 거친 벽돌의 구가 남아 있어야 한다.
constexpr double StreamedCornellMinCoarseSampleRatio = 0.001;

// 찍는 화면이다. 뒤의 화면은 앞의 화면을 기준으로 삼는다.
enum StreamedCornellView : usize {
    CornellWhole,
    CornellStreamed,
    CornellUnloaded,
    CornellReloaded,
    // 아래 넷은 같은 차례로 볼륨 표본을 켠 것이다.
    CornellWholeSamples,
    CornellStreamedSamples,
    CornellUnloadedSamples,
    CornellReloadedSamples,
    CornellViewCount
};

struct StreamedCornellShot {
    const char* name;
    const char* level;
    // `--streaming-cells`의 값이다. null이면 주지 않는다.
    const char* cells;
    bool showsSamples;
};

constexpr StreamedCornellShot StreamedCornellShots[CornellViewCount] = {
    {"whole", "/Game/Maps/CornellBox", nullptr, false},
    {"streamed", "/Game/Maps/CornellBoxStreaming", nullptr, false},
    {"unloaded", "/Game/Maps/CornellBoxStreaming", "unloaded", false},
    {"reloaded", "/Game/Maps/CornellBoxStreaming", "reloaded", false},
    {"whole-samples", "/Game/Maps/CornellBox", nullptr, true},
    {"streamed-samples", "/Game/Maps/CornellBoxStreaming", nullptr, true},
    {"unloaded-samples", "/Game/Maps/CornellBoxStreaming", "unloaded", true},
    {"reloaded-samples", "/Game/Maps/CornellBoxStreaming", "reloaded", true}};

struct StreamedCornellCapture {
    explicit StreamedCornellCapture(Allocator& allocator) noexcept : decoded(allocator) {
    }

    raster::DecodeResult decoded;
    VolumeLightmapReport report;
};

// 자식의 로그에 셀 cells개를 모두 내린 줄과, isReloaded면 모두 다시 올린 줄이 있는지다.
bool HasMovedCells(StringView log, uint32 cells, bool isReloaded) noexcept {
    char lines[3][96];
    FixedStringBuilder unloading{Span<char>(lines[0])};
    FixedStringBuilder unloaded{Span<char>(lines[1])};
    FixedStringBuilder reloaded{Span<char>(lines[2])};
    return unloading.TryAppendFormat(
               "[Info][Sandbox.StreamingCells] Unloading {} of {} streaming cells", cells, cells) &&
           unloaded.TryAppendFormat("[Info][Sandbox.StreamingCells] Unloaded {} streaming cells",
                                    cells) &&
           reloaded.TryAppendFormat("[Info][Sandbox.StreamingCells] Reloaded {} streaming cells",
                                    cells) &&
           log.Contains(unloading.View(), StringComparison::CaseSensitive) &&
           log.Contains(unloaded.View(), StringComparison::CaseSensitive) &&
           (!isReloaded || log.Contains(reloaded.View(), StringComparison::CaseSensitive));
}

// shot을 자식 프로세스로 찍는다. cells는 레벨의 셀 수로, 셀을 움직이는 화면이 로그와 견준다.
// 실패하면 원인을 출력하고 거짓이다. Error 줄도 실패다: 벽돌을 세지 못했거나 표본을 그리지 못한
// 까닭이 판정의 숫자에는 드러나지 않는다.
bool CaptureStreamedCornell(Allocator& allocator, StringView root, const StreamedCornellShot& shot,
                            uint32 cells, StreamedCornellCapture& out) noexcept {
    String assignment(allocator);
    String capture(allocator);
    String level(allocator);
    char frames[24];
    char captureFrames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    FixedStringBuilder captureFramesText{Span<char>(captureFrames)};
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root) ||
        !framesText.TryAppendFormat("{}", WorldScreenFrameLimit) ||
        !captureFramesText.TryAppendFormat("{}", StreamedCornellFrame) ||
        !capture.TryAppend(root) || !capture.TryAppend("/../../StreamedCornell-") ||
        !capture.TryAppend(StringView(shot.name)) || !capture.TryAppend(".png") ||
        !level.TryAppend("--level=") || !level.TryAppend(StringView(shot.level))) {
        printf("  [FAIL] engine host: streamed Cornell box %s (out of memory)\n", shot.name);
        return false;
    }

    platform::ProcessArgument arguments[17] = {{"--engine", 8},
                                               {"--window", 8},
                                               {"--fixed-frame-delta", 19},
                                               {"--no-splash", 11},
                                               {"--ignore-input", 14},
                                               {"--frames", 8},
                                               {frames, framesText.ByteCount()},
                                               MainScreenGraphicsArgument(),
                                               {level.CStr(), level.View().ByteCount()},
                                               {"--capture", 9},
                                               {capture.CStr(), capture.View().ByteCount()},
                                               {"--capture-after-scene-ready", 27},
                                               {captureFrames, captureFramesText.ByteCount()},
                                               {assignment.CStr(), assignment.View().ByteCount()}};
    usize count = 14;
    if (shot.cells != nullptr) {
        arguments[count++] = {"--streaming-cells", 17};
        arguments[count++] = {shot.cells, StringView(shot.cells).ByteCount()};
    }

    if (shot.showsSamples) {
        arguments[count++] = {"--volume-lightmap-samples", 25};
    }

    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(Span<const platform::ProcessArgument>(arguments, count),
                                    errorText, sizeof(errorText));
    const bool passed =
        child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), out.decoded) &&
        out.decoded.image.width != 0 && FindVolumeLightmapReport(child.stderrText, out.report) &&
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive) &&
        (shot.cells == nullptr ||
         HasMovedCells(child.stderrText, cells, StringView(shot.cells) == StringView("reloaded")));
    if (!passed) {
        printf("  [FAIL] engine host: streamed Cornell box %s capture (exit %u%s)\n%.*s\n",
               shot.name, child.code, child.isTruncated ? ", log truncated" : "",
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return passed;
}

// captures의 마지막 화면을 앞의 화면과 견주고 결과를 출력한다. 화면마다의 판정은 Docs/Design/Ignis
// 14.17.7·14.17.9절의 표다.
bool JudgeStreamedCornell(const Array<StreamedCornellCapture>& captures) noexcept {
    const usize view = captures.Size() - 1;
    const char* name = StreamedCornellShots[view].name;
    const auto imageOf = [&](usize index) noexcept -> const raster::RasterImage& {
        return captures[index].decoded.image;
    };
    const raster::RasterImage& image = imageOf(view);
    const VolumeLightmapReport& report = captures[view].report;
    const VolumeLightmapReport& streamed =
        captures[view < CornellStreamedSamples ? view : usize{CornellStreamedSamples}].report;
    const double pixels = static_cast<double>(image.width) * image.height;
    const double box = static_cast<double>(CountBoxPixels(image)) / pixels;
    // 표본을 켠 화면과 끈 화면이 다른 화소가 구다.
    const double samples = view >= CornellWholeSamples
                               ? MismatchRatio(image, imageOf(view - CornellWholeSamples))
                               : 0.0;
    // 셀의 조각이 모두 켜져 있는지다.
    const bool hasCells = report.brickCells != 0 && report.cellParts == report.brickCells;
    // 상자나 구의 화소만 센다. 화면 전체로 나누면 늘 검은 절반이 차이를 가린다.
    const auto matches = [&](usize expected, double part, bool passed) noexcept {
        const double ratio = part > 0.0 ? MismatchRatio(image, imageOf(expected)) / part : 1.0;
        const bool isSame = passed && ratio <= WorldScreenMaxMismatchRatio;
        printf("  [%s] engine host: streamed Cornell box %s matches %s (%.4f%% differing %s "
               "pixels, %u of %u cell parts",
               isSame ? "PASS" : "FAIL", name, StreamedCornellShots[expected].name, ratio * 100.0,
               view >= CornellWholeSamples ? "sample" : "box", report.cellParts, report.brickCells);
        if (view >= CornellWholeSamples) {
            printf(", %u of %u bricks, samples fill %.2f%%", report.bricks,
                   captures[expected].report.bricks, samples * 100.0);
        }

        printf(")\n");
        return isSame;
    };

    switch (view) {
    case CornellWhole: {
        const bool passed = box >= StreamedCornellMinBoxRatio;
        printf("  [%s] engine host: Cornell box fills %.2f%% of the screen\n",
               passed ? "PASS" : "FAIL", box * 100.0);
        return passed;
    }
    case CornellStreamed:
        // 볼륨의 조각을 기다리지 않고 찍으므로 조각 수는 보지 않는다(표본을 켠 화면이 본다).
        return matches(CornellWhole,
                       static_cast<double>(CountBoxPixels(imageOf(CornellWhole))) / pixels, true);
    case CornellUnloaded: {
        const bool passed = box <= StreamedCornellMaxEmptyRatio;
        printf("  [%s] engine host: streamed Cornell box is empty without its cells (%.4f%% lit "
               "pixels)\n",
               passed ? "PASS" : "FAIL", box * 100.0);
        return passed;
    }
    case CornellReloaded:
        return matches(CornellStreamed,
                       static_cast<double>(CountBoxPixels(imageOf(CornellStreamed))) / pixels,
                       hasCells);
    case CornellWholeSamples: {
        const bool passed = samples >= StreamedCornellMinSampleRatio &&
                            samples <= StreamedCornellMaxSampleRatio && report.bricks != 0;
        printf("  [%s] engine host: Cornell box volume lightmap samples fill %.2f%% of the screen "
               "(%u bricks)\n",
               passed ? "PASS" : "FAIL", samples * 100.0, report.bricks);
        return passed;
    }
    case CornellStreamedSamples:
        return matches(CornellWholeSamples, samples,
                       hasCells && report.bricks == captures[CornellWholeSamples].report.bricks);
    case CornellUnloadedSamples: {
        // 거친 벽돌만 남아야 한다: 셀이 가졌던 벽돌이 모두 빠지고 나머지는 그대로다.
        const bool passed = report.cellParts == 0 && report.bricks != 0 &&
                            report.bricks + streamed.loadedCellBricks == streamed.bricks &&
                            samples >= StreamedCornellMinCoarseSampleRatio;
        printf("  [%s] engine host: streamed Cornell box keeps its coarse bricks without its cells "
               "(%u of %u bricks, %u cell parts, samples fill %.2f%%)\n",
               passed ? "PASS" : "FAIL", report.bricks, streamed.bricks, report.cellParts,
               samples * 100.0);
        return passed;
    }
    case CornellReloadedSamples:
        return matches(CornellStreamedSamples, samples,
                       hasCells && report.bricks == streamed.bricks);
    default:
        return false;
    }
}

// 스트리밍한 구운 레벨의 화면이 스트리밍하지 않은 같은 레벨과 같은지, 셀을 모두 내렸다가 다시
// 올려도 같은지 본다. 빛이 모두 라이트맵에서 오므로 셀이 자기 조명을 잃으면 그 물체가 검게 나온다.
// 볼륨 라이트맵은 그 레벨의 물체에 쓰이지 않으므로 표본을 구로 보여 같은 것을 본다. TestContent
// 쿠킹이 없으면 NOT RUN(2)이다. 통과 0, 실패 1이다.
uint32 CheckStreamedCornellBox() noexcept {
    if (!RunsOnMainScreenGraphics("streamed Cornell box")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: streamed Cornell box (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    Array<StreamedCornellCapture> captures(allocator);
    if (!captures.TryReserve(CornellViewCount)) {
        return 1;
    }

    for (const StreamedCornellShot& shot : StreamedCornellShots) {
        const uint32 cells =
            captures.Size() > CornellStreamed ? captures[CornellStreamed].report.cells : 0;
        if (!captures.TryEmplaceBack(allocator) ||
            !CaptureStreamedCornell(allocator, root.View(), shot, cells,
                                    captures[captures.Size() - 1]) ||
            !JudgeStreamedCornell(captures)) {
            return 1;
        }
    }

    return 0;
}

// 묶은 메시 화면 시험의 값이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.10절). 자동 노출이
// 가라앉을 만큼 기다린다.
constexpr uint32 MeshBatchFrame = 240;
// 빨강이나 초록 화소는 그 채널이 이 값을 넘고 나머지 둘의 1.5배보다 밝다. 노출이
// 밝으면 톤 매핑이 채널 차이를 줄여, 초록 머티리얼은 두 배에 못 미친다.
constexpr uint32 MeshBatchMinChannel = 24;
constexpr double MeshBatchMinColorRatio = 0.01;
constexpr uint32 MeshBatchTileSize = 16;

// channel이 나머지 두 색보다 뚜렷이 밝은 화소의 비율이다.
double DominantColorRatio(const raster::RasterImage& image, usize channel) noexcept {
    const usize pixels = static_cast<usize>(image.width) * image.height;
    usize count = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const uint8* color = image.pixels.Data() + pixel * 4;
        const uint32 value = color[channel];
        count += value > MeshBatchMinChannel && 2 * value > 3u * color[(channel + 1) % 3] &&
                         2 * value > 3u * color[(channel + 2) % 3]
                     ? 1u
                     : 0u;
    }

    return pixels == 0 ? 0.0 : static_cast<double>(count) / static_cast<double>(pixels);
}

// 크기가 같은 두 이미지에서 화소의 절반 넘게 어긋난 칸의 수다. 물체 하나가 빠지거나 자리가 틀리면
// 칸이 통째로 어긋난다. 경계에만 생기는 차이는 세지 않는다.
uint32 CountMismatchedTiles(const raster::RasterImage& left,
                            const raster::RasterImage& right) noexcept {
    uint32 tiles = 0;
    for (uint32 top = 0; top < left.height; top += MeshBatchTileSize) {
        for (uint32 start = 0; start < left.width; start += MeshBatchTileSize) {
            const uint32 bottom = math::Min(top + MeshBatchTileSize, left.height);
            const uint32 end = math::Min(start + MeshBatchTileSize, left.width);
            uint32 mismatched = 0;
            for (uint32 y = top; y < bottom; ++y) {
                for (uint32 x = start; x < end; ++x) {
                    const usize pixel = static_cast<usize>(y) * left.width + x;
                    mismatched += IsPixelMismatched(left, right, pixel) ? 1u : 0u;
                }
            }

            tiles += mismatched * 2 > (bottom - top) * (end - start) ? 1u : 0u;
        }
    }

    return tiles;
}

// 레벨의 정적 메시를 묶은 prefab이 원본 레벨과 같은 그림인지 본다. 두 레벨은 광원과 PlayerStart가
// 같다. TestContent 쿠킹이 없으면 NOT RUN(2)이다. 통과 0, 실패 1이다.
uint32 CheckMeshBatch() noexcept {
    if (!RunsOnMainScreenGraphics("mesh batch")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: mesh batch (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    struct Shot {
        const char* name;
        StringView level;
    };

    constexpr Shot Shots[] = {{"original", "--level=/Game/Maps/MeshBatchYard"},
                              {"batched", "--level=/Game/Maps/MeshBatchYardBatched"}};
    constexpr usize ShotCount = sizeof(Shots) / sizeof(Shots[0]);
    String assignment(allocator);
    char frames[24];
    char captureFrames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    FixedStringBuilder captureFramesText{Span<char>(captureFrames)};
    Array<raster::DecodeResult> images(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View()) ||
        !framesText.TryAppendFormat("{}", WorldScreenFrameLimit) ||
        !captureFramesText.TryAppendFormat("{}", MeshBatchFrame) || !images.TryReserve(ShotCount)) {
        return 1;
    }

    for (const Shot& shot : Shots) {
        String capture(allocator);
        if (!capture.TryAppend(root.View()) || !capture.TryAppend("/../../MeshBatch-") ||
            !capture.TryAppend(StringView(shot.name)) || !capture.TryAppend(".png") ||
            !images.TryEmplaceBack(allocator)) {
            return 1;
        }

        const platform::ProcessArgument arguments[] = {
            {"--engine", 8},
            {"--window", 8},
            {"--fixed-frame-delta", 19},
            {"--no-splash", 11},
            {"--ignore-input", 14},
            {"--frames", 8},
            {frames, framesText.ByteCount()},
            MainScreenGraphicsArgument(),
            {shot.level.Data(), shot.level.ByteCount()},
            {"--capture", 9},
            {capture.CStr(), capture.View().ByteCount()},
            {"--capture-after-scene-ready", 27},
            {captureFrames, captureFramesText.ByteCount()},
            {assignment.CStr(), assignment.View().ByteCount()}};
        static char errorText[SelfTestOutputBytes];
        const ChildRun child = RunChild(Span<const platform::ProcessArgument>(arguments), errorText,
                                        sizeof(errorText));
        raster::DecodeResult& decoded = images[images.Size() - 1];
        if (!child.exited || child.code != 0 || !LoadPng(allocator, capture.CStr(), decoded) ||
            decoded.image.width == 0) {
            printf("  [FAIL] engine host: mesh batch %s capture (exit %u%s)\n%.*s\n", shot.name,
                   child.code, child.isTruncated ? ", log truncated" : "",
                   static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
            return 1;
        }
    }

    // 빈 화면끼리 같다고 통과하지 않게 원본에 상자들이 보이는지 먼저 본다.
    const raster::RasterImage& original = images[0].image;
    const raster::RasterImage& batched = images[1].image;
    const double red = DominantColorRatio(original, 0);
    const double green = DominantColorRatio(original, 1);
    const bool isFilled = red >= MeshBatchMinColorRatio && green >= MeshBatchMinColorRatio;
    printf("  [%s] engine host: the mesh batch source shows its blocks (%.2f%% red, %.2f%% green "
           "pixels)\n",
           isFilled ? "PASS" : "FAIL", red * 100.0, green * 100.0);
    const double ratio = MismatchRatio(batched, original);
    const bool isSameSize = batched.width == original.width && batched.height == original.height;
    const uint32 tiles = isSameSize ? CountMismatchedTiles(batched, original) : 0;
    const bool isSame = isSameSize && ratio <= WorldScreenMaxMismatchRatio && tiles == 0;
    printf("  [%s] engine host: the batched level matches its source (%.4f%% differing pixels, %u "
           "differing tiles)\n",
           isSame ? "PASS" : "FAIL", ratio * 100.0, tiles);
    return isFilled && isSame ? 0u : 1u;
}

// 머티리얼 쇼케이스 화면 시험(Docs/Design/MaterialSystem 20.6·20.24절)의 프레임 수다(쇼케이스
// 에셋이 로드·업로드되고 HDRI 하늘에서 자동 노출이 맞춰질 만큼 — 2초에는 화면이 하얗게 날아 있다).
constexpr uint32 ShowcaseFrames = 300;

// 쇼케이스 색 표본이다(20.24절): 전시물 하나를 `--showcase-focus`로 바로 보고(구체 중심이 화면
// 가운데), 구체 중심 ShowcaseProbeDrop 아래(하이라이트를 피한다)를 바로 보기 카메라로 투영한 자리의
// 정사각형 평균에서 high 채널이 low 채널의 ratio배 이상이고 high가 minHigh 이상이어야 한다. 같은
// 부모 M_ShowcaseStandard의 인스턴스가 빨강·파랑·금색으로 갈리면 인스턴스 override가 그려진
// 것이다(엔진 기본 머티리얼은 회색이다). 빨강 인스턴스를 부모로 한 런타임 머티리얼은 BaseColor만
// 초록으로 바꾼다(지형 14.4.2절 TNR1c2). 문턱은 HDRI 하늘 300프레임에서 잰 값의 약 80%다.
struct ShowcaseProbe {
    const char* name;
    const char* focus;
    uint32 high;
    uint32 low;
    double ratio;
    uint32 minHigh;
    // 구체를 런타임 머티리얼로 초록으로 칠한다(`--showcase-focus-recolor`).
    bool recolor = false;
};

constexpr ShowcaseProbe ShowcaseProbes[] = {
    {"MI_GlossyPlastic (red instance)", "MI_GlossyPlastic", 0, 1, 2.3, 37},
    {"MI_GlossyPlastic (runtime material, green)", "MI_GlossyPlastic", 1, 0, 1.8, 37, true},
    {"MI_RoughPlastic (blue instance)", "MI_RoughPlastic", 2, 0, 6.0, 66},
    {"MI_Gold (metal instance)", "MI_Gold", 0, 2, 1.35, 75},
    {"M_CarPaint (clear coat)", "M_CarPaint", 0, 1, 1.8, 37},
    {"M_Leaf (two-sided foliage)", "M_Leaf", 1, 2, 1.65, 146},
    {"MI_GoatEye (eye instance)", "MI_GoatEye", 0, 2, 1.65, 51},
    {"MI_RedHair (hair instance)", "MI_RedHair", 0, 2, 1.3, 17},
    {"MI_WaterOcean (water instance)", "MI_WaterOcean", 2, 0, 1.9, 23},
};

// 표본이 구체 중심에서 내려간 거리(cm)와 평균을 내는 정사각형의 반 폭(pixel)이다.
constexpr double ShowcaseProbeDrop = 22.0;
constexpr int32 ShowcaseProbeRadius = 6;

// 바로 보기 화면에서 표본의 세로 비율 자리다: 카메라(궤도에서 ExhibitFacingLead 앞, 레일 + 좌석
// 높이)에서 구체 중심까지 거리, pawn 카메라 기본 수평 시야, capture 화면비로 투영한다(궤도 굽음·
// 기울임은 무시 — 표본은 구체 반지름 안쪽 절반쯤이라 몇 pixel 어긋나도 구체 안이다).
double ShowcaseProbeY(uint32 width, uint32 height) noexcept {
    const double along = showcase_tour::ExhibitFacingLead;
    const double across = showcase_track::ExhibitSideOffset;
    const double drop = showcase_tour::SeatHeight - showcase_track::ExhibitSphereAboveRail;
    const double distance = math::Sqrt(along * along + across * across + drop * drop);
    const double halfVertical =
        math::Tan(math::DegreesToRadians(CameraComponent::DefaultFieldOfView * 0.5)) *
        static_cast<double>(height) / static_cast<double>(width);
    return 0.5 + (ShowcaseProbeDrop / distance) / halfVertical * 0.5;
}

// 쇼케이스를 frames 프레임 자식 실행해 capture를 읽는다(focus가 있으면 그 전시물 바로 보기,
// recolor면 그 구체를 다시 칠하기, tour면 역 정차부터 탑승). Error 줄이 없어야 하고, 자식 로그는
// log에 복사한다(잘리면 앞부분). 통과 0, 실패 1(원인을 출력한다), 자식 프로세스를 띄울 수 없으면
// 2다.
uint32 CaptureShowcase(Allocator& allocator, StringView root, StringView captureName,
                       const char* focus, bool recolor, bool tour, uint32 frames,
                       raster::DecodeResult& decoded, String& log) noexcept {
    String capture(allocator);
    if (!capture.TryAppend(root) || !capture.TryAppend("/../../") ||
        !capture.TryAppend(captureName)) {
        printf("  [FAIL] engine host: material showcase (could not build the capture path)\n");
        return 1;
    }

    char framesBuffer[24];
    FixedStringBuilder framesText{Span<char>(framesBuffer)};
    (void)framesText.TryAppendFormat("{}", frames);
    platform::ProcessArgument arguments[16] = {{"--engine", 8},
                                               {"--window", 8},
                                               {"--no-splash", 11},
                                               {"--frames", 8},
                                               {framesBuffer, framesText.ByteCount()},
                                               MainScreenGraphicsArgument(),
                                               {"--showcase", 10},
                                               {"materials", 9},
                                               {"--ignore-input", 14},
                                               {"--fixed-frame-delta", 19},
                                               {"--capture", 9},
                                               {capture.CStr(), capture.View().ByteCount()}};
    usize count = 12;
    if (focus != nullptr) {
        arguments[count++] = {"--showcase-focus", 16};
        arguments[count++] = {focus, StringView(focus).ByteCount()};
    }

    if (recolor) {
        arguments[count++] = {"--showcase-focus-recolor", 24};
    }

    if (tour) {
        arguments[count++] = {"--showcase-tour", 15};
    }

    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(Span<const platform::ProcessArgument>(arguments, count),
                                    errorText, sizeof(errorText));
    if (child.unsupported) {
        return 2;
    }

    log.Clear();
    (void)log.TryAppend(child.stderrText);
    const bool captured =
        child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), decoded);
    const bool clean =
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    if (!captured || !clean) {
        printf("  [FAIL] engine host: material showcase run %.*s (exit %u, captured %d, no error "
               "lines %d)\n%.*s\n",
               static_cast<int>(captureName.ByteCount()), captureName.Data(), child.code,
               captured ? 1 : 0, clean ? 1 : 0, static_cast<int>(child.stderrText.ByteCount()),
               child.stderrText.Data());
        return 1;
    }

    return 0;
}

// 로그에서 prefix로 시작하는 줄의 나머지(줄 끝까지)다. 없으면 빈 view다.
StringView LogLineAfter(StringView log, StringView prefix) noexcept {
    const usize at = log.Find(prefix, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return StringView();
    }

    const usize begin = at + prefix.ByteCount();
    usize end = begin;
    while (end < log.ByteCount() && log.Data()[end] != '\n' && log.Data()[end] != '\r') {
        ++end;
    }

    return log.SliceBytes(begin, end - begin);
}

// 쇼케이스 화면 시험이다(20.6·20.24절): TestContent 쿠킹으로 D3D12 창 엔진을 표본마다
// `--showcase materials --showcase-focus <전시물>`로 자식 실행해 capture하고, 쇼케이스 로그 줄이
// 있고 Error 줄이 없는지(찾지 못한 에셋·렌더 실패·탑승 경로 한계 넘음), 탑승 경로 검사 줄이 한계
// 안인지, 전시물 색이 머티리얼대로인지 본다. 쿠킹이 없으면 NOT RUN(2)이고 실패 수(0·1)를 돌려준다.
uint32 CheckMaterialShowcase() noexcept {
    if (!RunsOnMainScreenGraphics("material showcase")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: material showcase (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    char expected[96];
    snprintf(expected, sizeof(expected),
             "[Info][Sandbox.Showcase] Material showcase: %u exhibits along a ",
             sandbox::MaterialShowcaseExhibitCount);
    uint32 failures = 0;
    bool rideChecked = false;
    String log(allocator);
    for (const ShowcaseProbe& probe : ShowcaseProbes) {
        char nameBuffer[96];
        FixedStringBuilder name{Span<char>(nameBuffer)};
        (void)name.TryAppendFormat("MaterialShowcase_{}{}.png", probe.focus,
                                   probe.recolor ? "_Runtime" : "");
        raster::DecodeResult decoded(allocator);
        const uint32 run = CaptureShowcase(allocator, root.View(), name.View(), probe.focus,
                                           probe.recolor, false, ShowcaseFrames, decoded, log);
        if (run == 2) {
            printf("  [NOT RUN] engine host: material showcase (this platform cannot start "
                   "processes)\n");
            return 2;
        }

        if (run != 0) {
            ++failures;
            continue;
        }

        if (!log.View().Contains(StringView(expected), StringComparison::CaseSensitive)) {
            printf("  [FAIL] engine host: material showcase %s run has no showcase log line\n",
                   probe.focus);
            ++failures;
            continue;
        }

        // 탑승 경로 검사(20.24절)는 맵을 채울 때마다 같은 줄을 남긴다 — 첫 실행에서 본다(한계를
        // 넘으면 Error 줄이라 위에서 이미 실패다).
        if (!rideChecked) {
            rideChecked = true;
            const StringView ride = LogLineAfter(
                log.View(), StringView("[Info][Sandbox.Showcase] Material showcase ride check: "));
            const bool within =
                ride.Contains(StringView("within limits"), StringComparison::CaseSensitive);
            printf("  [%s] engine host: material showcase coaster ride %.*s\n",
                   within ? "PASS" : "FAIL", static_cast<int>(ride.ByteCount()), ride.Data());
            failures += within ? 0u : 1u;
        }

        const raster::RasterImage& image = decoded.image;
        const int32 cx = static_cast<int32>(0.5 * image.width);
        const int32 cy =
            static_cast<int32>(ShowcaseProbeY(image.width, image.height) * image.height);
        uint64 sums[3]{};
        uint64 count = 0;
        for (int32 y = cy - ShowcaseProbeRadius; y <= cy + ShowcaseProbeRadius; ++y) {
            for (int32 x = cx - ShowcaseProbeRadius; x <= cx + ShowcaseProbeRadius; ++x) {
                if (x < 0 || y < 0 || x >= static_cast<int32>(image.width) ||
                    y >= static_cast<int32>(image.height)) {
                    continue;
                }

                const usize pixel =
                    usize{static_cast<uint32>(y)} * image.width + static_cast<uint32>(x);
                for (usize channel = 0; channel < 3; ++channel) {
                    sums[channel] += image.pixels[pixel * 4 + channel];
                }

                ++count;
            }
        }

        const double high = count ? static_cast<double>(sums[probe.high]) / count : 0.0;
        const double low = count ? static_cast<double>(sums[probe.low]) / count : 0.0;
        const bool matched = high >= probe.minHigh && high >= low * probe.ratio;
        printf("  [%s] engine host: material showcase %s color at (%d, %d): channel %u %.1f, "
               "channel %u %.1f (wanted >= %.2f x and >= %u) (%s)\n",
               matched ? "PASS" : "FAIL", probe.name, cx, cy, probe.high, high, probe.low, low,
               probe.ratio, probe.minHigh, MainScreenGraphics());
        failures += matched ? 0u : 1u;
    }

    return failures == 0 ? 0 : 1;
}

// 역 노출 화면 시험(Docs/Design/MaterialSystem 20.14·20.24절)의 시점이다(고정 프레임 시간
// 1/60초): 터널 안(정차 + 가속 시간의 TunnelInsideLaunchFraction — 출구에서 약 950 cm 안쪽, HDRI
// 첫 2초 자동 노출이 맞춰진 뒤)과 터널 출구에 닿을 때(정차 + 정차점에서 출구까지 가속 시간). 가속은
// smootherstep이라 평균 속도가 순항의 반이다.
constexpr double ShowcaseFrameRate = 60.0;
constexpr double StationLaunchDistance = showcase_track::TunnelExitX - showcase_track::Points[0][0];
constexpr double StationLaunchSeconds = 2.0 * StationLaunchDistance / showcase_tour::CruiseSpeed;
constexpr double TunnelInsideLaunchFraction = 0.6;
constexpr uint32 TunnelInsideFrames = static_cast<uint32>(
    (showcase_tour::StationDwellSeconds + StationLaunchSeconds * TunnelInsideLaunchFraction) *
        ShowcaseFrameRate +
    0.5);
constexpr uint32 TunnelExitFrames = static_cast<uint32>(
    (showcase_tour::StationDwellSeconds + StationLaunchSeconds) * ShowcaseFrameRate + 0.5);

// 밝기를 재는 자리(capture 크기에 대한 비율)와 정사각형 반 폭(pixel)이다: 터널 안 화면의 왼쪽 벽,
// 출구 너머 하늘.
constexpr double TunnelWallX = 0.08;
constexpr double TunnelWallY = 0.5;
constexpr double TunnelSkyX = 0.5;
constexpr double TunnelSkyY = 0.33;
constexpr int32 TunnelRegionRadius = 24;

// 문턱(RGB 평균 0–255)이다. 잰 값(20.24절 역, 출구에서 약 950 cm 안쪽)은 벽 68·하늘 254·출구 하늘
// 211(노출 볼륨이 없으면 벽이 약 120으로 열린다)이다. 벽 문턱은 잰 값의 1.25배, 출구에 닿을 때
// 하늘은 터널 안의 0.9배 이하로 가라앉는다(노출이 따라 내려간다).
constexpr double TunnelWallMax = 85.0;
constexpr double TunnelSkyMin = 200.0;
constexpr double TunnelSkySettleRatio = 0.9;

// capture 한 장의 정사각형 RGB 평균 밝기다.
double RegionBrightness(const raster::RasterImage& image, double fx, double fy) noexcept {
    const int32 cx = static_cast<int32>(fx * image.width);
    const int32 cy = static_cast<int32>(fy * image.height);
    uint64 sum = 0;
    uint64 count = 0;
    for (int32 y = cy - TunnelRegionRadius; y <= cy + TunnelRegionRadius; ++y) {
        for (int32 x = cx - TunnelRegionRadius; x <= cx + TunnelRegionRadius; ++x) {
            if (x < 0 || y < 0 || x >= static_cast<int32>(image.width) ||
                y >= static_cast<int32>(image.height)) {
                continue;
            }

            const usize pixel =
                usize{static_cast<uint32>(y)} * image.width + static_cast<uint32>(x);
            for (usize channel = 0; channel < 3; ++channel) {
                sum += image.pixels[pixel * 4 + channel];
            }

            count += 3;
        }
    }

    return count ? static_cast<double>(sum) / static_cast<double>(count) : 0.0;
}

// 역 노출 화면 시험이다(20.14·20.24절): 터널 노출 볼륨이 실제 view 노출을 바꾸는지 끝에서 끝까지
// 본다. (가) 정차 중 벽이 어둡고 출구 너머 하늘이 날아가며, (나) 출구에 닿을 때 하늘이 정차 중보다
// 가라앉아 있다(출구가 화면을 채워 가는 동안 자동 노출이 따라 내려감 — 볼륨은 밝기 하한만 건다).
// 쿠킹이 없거나 자식 프로세스를 띄울 수 없으면 NOT RUN(2)이고 실패 수(0·1)를 돌려준다.
uint32 CheckMaterialShowcaseTunnelExposure() noexcept {
    if (!RunsOnMainScreenGraphics("material showcase tunnel exposure")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf(
            "  [NOT RUN] engine host: material showcase tunnel exposure (no TestContent cook)\n");
        return 2;
    }

    raster::DecodeResult inside(allocator);
    raster::DecodeResult atExit(allocator);
    String log(allocator);
    const uint32 runs[] = {
        CaptureShowcase(allocator, root.View(), StringView("MaterialShowcaseStation.png"), nullptr,
                        false, true, TunnelInsideFrames, inside, log),
        CaptureShowcase(allocator, root.View(), StringView("MaterialShowcaseStationExit.png"),
                        nullptr, false, true, TunnelExitFrames, atExit, log)};
    for (const uint32 run : runs) {
        if (run == 2) {
            printf("  [NOT RUN] engine host: material showcase tunnel exposure (this platform "
                   "cannot start processes)\n");
            return 2;
        }
    }

    if (runs[0] != 0 || runs[1] != 0) {
        return 1;
    }

    const double wall = RegionBrightness(inside.image, TunnelWallX, TunnelWallY);
    const double sky = RegionBrightness(inside.image, TunnelSkyX, TunnelSkyY);
    const double exitSky = RegionBrightness(atExit.image, TunnelSkyX, TunnelSkyY);
    const bool passed =
        wall <= TunnelWallMax && sky >= TunnelSkyMin && exitSky <= sky * TunnelSkySettleRatio;
    printf("  [%s] engine host: material showcase station keeps its tunnel walls dark (%.1f, limit "
           "%.1f) with the exit blown out (%.1f, at least %.1f), and the exposure settles by the "
           "exit (sky %.1f at frame %u, at most %.2f x) (%s)\n",
           passed ? "PASS" : "FAIL", wall, TunnelWallMax, sky, TunnelSkyMin, exitSky,
           TunnelExitFrames, TunnelSkySettleRatio, MainScreenGraphics());
    return passed ? 0u : 1u;
}

// HDRI 하늘 검사(Renderer 28.10.2절 RS5h2)의 프레임 수(자동 노출이 맞춰지는 4초)·영역 반 폭
// (pixel)과 기준이다. 기본 맵 카메라는 +X를 보고 해는 왼쪽 위(방위 −55.7°, 고도 47.9° — 화면 밖)다.
// - 하늘: 화면 맨 위 가운데의 파랑이 빨강의 HdriSkyBlueRatio배 이상(맑은 하늘).
// - 해 쪽: 지평선 위 왼쪽(해 쪽) 밝기가 오른쪽의 HdriSunSideRatio배 이상(돔 방향).
// - 그림자: cube 오른쪽 앞 바닥(해 반대쪽 그림자)이 왼쪽 앞 바닥의 HdriShadowRatio배 이하(해
//   directional 방향).
constexpr uint32 HdriSkyFrames = 240;
constexpr int32 HdriRegionRadius = 4;
constexpr double HdriSkyBlueRatio = 1.3;
constexpr double HdriSunSideRatio = 1.15;
constexpr double HdriShadowRatio = 0.85;

// capture 한 장의 정사각형 채널 평균이다.
void HdriRegionChannels(const raster::RasterImage& image, double fx, double fy,
                        double (&out)[3]) noexcept {
    const int32 cx = static_cast<int32>(fx * image.width);
    const int32 cy = static_cast<int32>(fy * image.height);
    uint64 sums[3]{};
    uint64 count = 0;
    for (int32 y = cy - HdriRegionRadius; y <= cy + HdriRegionRadius; ++y) {
        for (int32 x = cx - HdriRegionRadius; x <= cx + HdriRegionRadius; ++x) {
            if (x < 0 || y < 0 || x >= static_cast<int32>(image.width) ||
                y >= static_cast<int32>(image.height)) {
                continue;
            }

            const usize pixel =
                usize{static_cast<uint32>(y)} * image.width + static_cast<uint32>(x);
            for (usize channel = 0; channel < 3; ++channel) {
                sums[channel] += image.pixels[pixel * 4 + channel];
            }

            ++count;
        }
    }

    for (usize channel = 0; channel < 3; ++channel) {
        out[channel] =
            count ? static_cast<double>(sums[channel]) / static_cast<double>(count) : 0.0;
    }
}

double HdriRegionBrightness(const raster::RasterImage& image, double fx, double fy) noexcept {
    double channels[3];
    HdriRegionChannels(image, fx, fy, channels);
    return (channels[0] + channels[1] + channels[2]) / 3.0;
}

// HDRI 하늘 검사다(28.10.2절): TestContent 쿠킹으로 D3D12 창 엔진을 기본 맵 `--sky hdri`로 자식
// 실행해 capture하고, HDRI 하늘 로그 줄이 있고 Error 줄이 없는지, 하늘·해 쪽·그림자 기준을 본다.
// 쿠킹이 없으면 NOT RUN(2)이고 실패 수(0·1)를 돌려준다.
uint32 CheckHdriSky() noexcept {
    if (!RunsOnMainScreenGraphics("HDRI sky")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: HDRI sky (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    String capture(allocator);
    if (!capture.TryAppend(root.View()) || !capture.TryAppend("/../../HdriSky.png")) {
        printf("  [FAIL] engine host: HDRI sky (could not build the capture path)\n");
        return 1;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", HdriSkyFrames);
    const platform::ProcessArgument arguments[] = {{"--engine", 8},
                                                   {"--window", 8},
                                                   {"--no-splash", 11},
                                                   {"--frames", 8},
                                                   {frames, framesText.ByteCount()},
                                                   MainScreenGraphicsArgument(),
                                                   {"--sky", 5},
                                                   {"hdri", 4},
                                                   {"--ignore-input", 14},
                                                   {"--fixed-frame-delta", 19},
                                                   {"--capture", 9},
                                                   {capture.CStr(), capture.View().ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    if (child.unsupported) {
        printf("  [NOT RUN] engine host: HDRI sky (this platform cannot start processes)\n");
        return 2;
    }

    raster::DecodeResult decoded(allocator);
    const bool captured =
        child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), decoded);
    const bool logged = child.stderrText.Contains(StringView("[Info][Sandbox.Sky] HDRI sky:"),
                                                  StringComparison::CaseSensitive);
    const bool clean =
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    if (!captured || !logged || !clean) {
        printf("  [FAIL] engine host: HDRI sky run (exit %u, captured %d, sky log %d, no error "
               "lines %d)\n%.*s\n",
               child.code, captured ? 1 : 0, logged ? 1 : 0, clean ? 1 : 0,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
        return 1;
    }

    const raster::RasterImage& image = decoded.image;
    double zenith[3];
    HdriRegionChannels(image, 0.5, 0.03, zenith);
    const double sunSide = HdriRegionBrightness(image, 0.1, 0.12);
    const double awaySide = HdriRegionBrightness(image, 0.9, 0.12);
    const double shadow = HdriRegionBrightness(image, 0.62, 0.655);
    const double lit = HdriRegionBrightness(image, 0.38, 0.655);
    const bool blue = zenith[2] >= zenith[0] * HdriSkyBlueRatio;
    const bool sunward = sunSide >= awaySide * HdriSunSideRatio;
    const bool shadowed = shadow <= lit * HdriShadowRatio;
    const bool passed = blue && sunward && shadowed;
    printf("  [%s] engine host: HDRI sky shows a blue zenith (B %.1f, R %.1f, at least %.2f x), a "
           "brighter sun side (%.1f vs %.1f, at least %.2f x) and the sun shadow to the right "
           "(%.1f vs %.1f, at most %.2f x) (%s)\n",
           passed ? "PASS" : "FAIL", zenith[2], zenith[0], HdriSkyBlueRatio, sunSide, awaySide,
           HdriSunSideRatio, shadow, lit, HdriShadowRatio, MainScreenGraphics());
    return passed ? 0u : 1u;
}

// 게임 HUD 검사(Docs/Design/UiToolkit 51.5절 "Sandbox HUD")의 프레임 수와 표본이다. 배치는
// UiSampleContent SandboxHud.cpp 상수(UI 단위 — 왼쪽 아래 기준 여백 32, 틀 320×28·안쪽 4, 줄 간격
// 12, 체력 0.72·기운 0.45)를 GameViewportDpiScale 배율로 픽셀에 옮긴다. 표본은 채운 부분 안이다.
// 프레임 수는 동작 표시줄 준비 gate의 상한이다(UG3c4c — 준비된 프레임의 SandboxHudCaptureAfter
// 뒤에 찍고 끝난다).
constexpr uint32 SandboxHudFrames = 240;
constexpr const char SandboxHudCaptureAfter[] = "2";
constexpr int32 SandboxHudRegionRadius = 2;
// 동작 표시줄 준비 Info 줄과 그 뒤 기대 문구다(아이콘이 보이는 실행·`ui.input.show_keys` 거짓
// 실행). 항목은 메뉴 둘과 inventory다(53.7.5절 UH3e4).
constexpr StringView SandboxHudReadyLine = "[Info][Sandbox] The HUD action bar is ready at frame";
constexpr StringView SandboxHudReadyShown = "3 entries, 3 icons shown";
constexpr StringView SandboxHudReadyHidden = "3 entries, 0 icons shown";
// 막대 표본의 UI x(채운 길이 안)와 아래에서 잰 UI y(틀 가운데)다.
constexpr double SandboxHudHealthX = 36.0 + 312.0 * 0.3;
constexpr double SandboxHudHealthFromBottom = 32.0 + 40.0 + 14.0;
constexpr double SandboxHudEnergyX = 36.0 + 312.0 * 0.2;
constexpr double SandboxHudEnergyFromBottom = 32.0 + 14.0;
// 막대 색은 그 채널이 다른 두 채널보다 이만큼(8비트) 커야 하고, 조준선은 가운데 둘레(반 폭
// SandboxHudCrosshairRadius) 안 화소 하나가 세 채널 모두 이 값 이상이어야 한다(선 두께 2 UI가
// 배율에 따라 1–2px이라 창 크기가 홀수이면 가운데 화소가 선 가장자리에 걸릴 수 있다).
constexpr double SandboxHudChannelLead = 40.0;
constexpr double SandboxHudCrosshairMin = 180.0;
constexpr int32 SandboxHudCrosshairRadius = 1;

// (x, y) 픽셀 둘레 정사각형(반 폭 radius)에서 세 채널 가운데 가장 작은 값이 가장 큰 화소의 채널
// 값이다(가장 밝은 흰색 화소).
void SandboxHudBrightest(const raster::RasterImage& image, int32 cx, int32 cy, int32 radius,
                         double (&out)[3]) noexcept {
    int32 best = -1;
    for (int32 y = cy - radius; y <= cy + radius; ++y) {
        for (int32 x = cx - radius; x <= cx + radius; ++x) {
            if (x < 0 || y < 0 || x >= static_cast<int32>(image.width) ||
                y >= static_cast<int32>(image.height)) {
                continue;
            }

            const usize pixel =
                usize{static_cast<uint32>(y)} * image.width + static_cast<uint32>(x);
            const uint8* rgb = &image.pixels[pixel * 4];
            const int32 low = math::Min(math::Min(int32{rgb[0]}, int32{rgb[1]}), int32{rgb[2]});
            if (low > best) {
                best = low;
                for (usize channel = 0; channel < 3; ++channel) {
                    out[channel] = rgb[channel];
                }
            }
        }
    }

    if (best < 0) {
        out[0] = out[1] = out[2] = 0;
    }
}

// (x, y) 픽셀 둘레 정사각형(반 폭 radius)의 채널 평균이다.
void SandboxHudChannels(const raster::RasterImage& image, int32 cx, int32 cy, int32 radius,
                        double (&out)[3]) noexcept {
    uint64 sums[3]{};
    uint64 count = 0;
    for (int32 y = cy - radius; y <= cy + radius; ++y) {
        for (int32 x = cx - radius; x <= cx + radius; ++x) {
            if (x < 0 || y < 0 || x >= static_cast<int32>(image.width) ||
                y >= static_cast<int32>(image.height)) {
                continue;
            }

            const usize pixel =
                usize{static_cast<uint32>(y)} * image.width + static_cast<uint32>(x);
            for (usize channel = 0; channel < 3; ++channel) {
                sums[channel] += image.pixels[pixel * 4 + channel];
            }

            ++count;
        }
    }

    for (usize channel = 0; channel < 3; ++channel) {
        out[channel] =
            count ? static_cast<double>(sums[channel]) / static_cast<double>(count) : 0.0;
    }
}

// lead 채널이 다른 두 채널보다 SandboxHudChannelLead 이상 큰지다.
bool SandboxHudChannelLeads(const double (&channels)[3], usize lead) noexcept {
    for (usize channel = 0; channel < 3; ++channel) {
        if (channel != lead && channels[lead] < channels[channel] + SandboxHudChannelLead) {
            return false;
        }
    }

    return true;
}

// 동작 표시줄 준비 Info 줄이 있고 그 줄에 expected가 있는지다.
bool SandboxHudReadyLogged(StringView log, StringView expected) noexcept {
    const usize at = log.Find(SandboxHudReadyLine, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return false;
    }

    const StringView rest = log.SliceBytes(at, log.ByteCount() - at);
    const usize end = rest.Find("\n", StringComparison::CaseSensitive);
    const StringView line = end == StringView::NotFound ? rest : rest.SliceBytes(0, end);
    return line.Contains(expected, StringComparison::CaseSensitive);
}

// CVar `ui.input.show_keys` 거짓이면 동작 표시줄 아이콘이 접히는지 본다(51.7절 UG3c4c — UG3c2·
// UG3c3 시험이 빌림 때문에 미룬 것): 같은 HUD 자식 실행에 `--set=ui.input.show_keys=false`를 더해
// 준비 줄이 SandboxHudReadyHidden이고 Error 줄이 없는지다. 통과면 참이고, 실패면 자식 출력을
// 찍는다.
bool CheckSandboxHudHiddenKeys(StringView root) noexcept {
    SystemAllocator allocator;
    String assignment(allocator);
    String capture(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root) ||
        !capture.TryAppend(root) || !capture.TryAppend("/../../SandboxHudHiddenKeys.png")) {
        return false;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", SandboxHudFrames);
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8},
        {"--window", 8},
        {"--no-splash", 11},
        {"--frames", 8},
        {frames, framesText.ByteCount()},
        MainScreenGraphicsArgument(),
        {"--ignore-input", 14},
        {"--fixed-frame-delta", 19},
        {"--hud", 5},
        {"--capture", 9},
        {capture.CStr(), capture.View().ByteCount()},
        {"--capture-after-hud-ready", 25},
        {SandboxHudCaptureAfter, sizeof(SandboxHudCaptureAfter) - 1},
        {"--set=ui.input.show_keys=false", 30},
        {assignment.CStr(), assignment.View().ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    const bool hidden =
        child.exited && child.code == 0 &&
        SandboxHudReadyLogged(child.stderrText, SandboxHudReadyHidden) &&
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    if (!hidden) {
        printf("%.*s\n", static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return hidden;
}

// 게임 HUD 검사다(51.5절): TestContent 쿠킹으로 D3D12 창 엔진을 `--hud --capture`로 자식 실행해
// HUD를 띄웠다는 Info 줄이 있고 Error 줄이 없는지, 캡처의 체력 막대가 빨강·기운 막대가 파랑이고
// 가운데 조준선이 밝은지 본다. 동작 표시줄(51.7절 UG3c4c)은 준비
// gate(`--capture-after-hud-ready`)로 찍고 준비 줄이 SandboxHudReadyShown인지,
// `ui.input.show_keys` 거짓 자식 실행은 SandboxHudReadyHidden인지 본다. 쿠킹이 없으면 NOT
// RUN(2), 쿠킹에 HUD가 없으면(낡은 쿠킹) 자식이 실패해 FAIL이다. 실패 수(0·1)를 돌려준다.
uint32 CheckSandboxHud() noexcept {
    if (!RunsOnMainScreenGraphics("sandbox HUD")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: sandbox HUD (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
        return 2;
    }

    String assignment(allocator);
    String capture(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View()) ||
        !capture.TryAppend(root.View()) || !capture.TryAppend("/../../SandboxHud.png")) {
        printf("  [FAIL] engine host: sandbox HUD (could not build the arguments)\n");
        return 1;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", SandboxHudFrames);
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8},
        {"--window", 8},
        {"--no-splash", 11},
        {"--frames", 8},
        {frames, framesText.ByteCount()},
        MainScreenGraphicsArgument(),
        {"--ignore-input", 14},
        {"--fixed-frame-delta", 19},
        {"--hud", 5},
        {"--capture", 9},
        {capture.CStr(), capture.View().ByteCount()},
        {"--capture-after-hud-ready", 25},
        {SandboxHudCaptureAfter, sizeof(SandboxHudCaptureAfter) - 1},
        {assignment.CStr(), assignment.View().ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    if (child.unsupported) {
        printf("  [NOT RUN] engine host: sandbox HUD (this platform cannot start processes)\n");
        return 2;
    }

    raster::DecodeResult decoded(allocator);
    const bool captured =
        child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), decoded);
    const bool shown = child.stderrText.Contains(StringView("[Info][Sandbox.Hud] Game HUD"),
                                                 StringComparison::CaseSensitive);
    const bool clean =
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool actions = SandboxHudReadyLogged(child.stderrText, SandboxHudReadyShown);
    if (!captured || !shown || !clean || !actions) {
        printf("  [FAIL] engine host: sandbox HUD run (exit %u, captured %d, HUD log %d, no error "
               "lines %d, action bar ready with icons %d — a cook without the HUD needs "
               "ui-sample-content and asset-cook)\n%.*s\n",
               child.code, captured ? 1 : 0, shown ? 1 : 0, clean ? 1 : 0, actions ? 1 : 0,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
        return 1;
    }

    const bool hiddenKeys = CheckSandboxHudHiddenKeys(root.View());
    printf("  [%s] engine host: sandbox HUD action bar shows its entries with their key icons "
           "(%.*s) and collapses the icons when ui.input.show_keys is false (%s)\n",
           hiddenKeys ? "PASS" : "FAIL", static_cast<int>(SandboxHudReadyShown.ByteCount()),
           SandboxHudReadyShown.Data(), MainScreenGraphics());
    if (!hiddenKeys) {
        return 1;
    }

    const raster::RasterImage& image = decoded.image;
    const double scale = GameViewportDpiScale(image.width, image.height);
    const auto pixelX = [&](double ui) noexcept { return static_cast<int32>(ui * scale); };
    const auto pixelY = [&](double fromBottom) noexcept {
        return static_cast<int32>(image.height) - static_cast<int32>(fromBottom * scale);
    };
    double health[3];
    double energy[3];
    double center[3];
    SandboxHudChannels(image, pixelX(SandboxHudHealthX), pixelY(SandboxHudHealthFromBottom),
                       SandboxHudRegionRadius, health);
    SandboxHudChannels(image, pixelX(SandboxHudEnergyX), pixelY(SandboxHudEnergyFromBottom),
                       SandboxHudRegionRadius, energy);
    SandboxHudBrightest(image, static_cast<int32>(image.width / 2),
                        static_cast<int32>(image.height / 2), SandboxHudCrosshairRadius, center);
    const bool red = SandboxHudChannelLeads(health, 0);
    const bool blue = SandboxHudChannelLeads(energy, 2);
    const bool bright = center[0] >= SandboxHudCrosshairMin &&
                        center[1] >= SandboxHudCrosshairMin && center[2] >= SandboxHudCrosshairMin;
    const bool passed = red && blue && bright;
    printf("  [%s] engine host: sandbox HUD draws a red health bar (%.0f %.0f %.0f), a blue energy "
           "bar (%.0f %.0f %.0f) and a bright crosshair (%.0f %.0f %.0f) at UI scale %.3f (%ux%u, "
           "%s)\n",
           passed ? "PASS" : "FAIL", health[0], health[1], health[2], energy[0], energy[1],
           energy[2], center[0], center[1], center[2], scale, image.width, image.height,
           MainScreenGraphics());
    return passed ? 0u : 1u;
}

// HUD 입력 모드 프레임이다(51.6절 "UG2b 세부"): UiOnly 동안 넣은 W(2번째 프레임, 놓음 3번째)는 UI가
// 받고, 5번째 프레임에 GameOnly로 돌린 뒤 넣은 W(7번째, 놓음 8번째)만 pawn에 간다.
constexpr uint32 HudInputFrames = 10;
constexpr const char HudInputUiOnlyUntil[] = "5";
constexpr const char HudInputUiKeyFrame[] = "2";
constexpr const char HudInputGameKeyFrame[] = "7";

// needle이 text에 몇 번 나오는지다(겹치지 않게 센다).
uint32 CountSandboxHudLines(StringView text, StringView needle) noexcept {
    uint32 count = 0;
    usize from = 0;
    while (from < text.ByteCount()) {
        const usize found = text.Find(needle, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromStart, from);
        if (found == StringView::NotFound) {
            break;
        }

        ++count;
        from = found + needle.ByteCount();
    }

    return count;
}

// HUD 입력 거르기 검사다(51.6절 "UG2b 세부"): TestContent 쿠킹으로 D3D12 창 엔진을 HUD UiOnly로
// 띄워, UiOnly 동안 넣은 키는 pawn에 가지 않고 GameOnly로 돌린 뒤 넣은 키만 가는지 본다(로그 한
// 줄). 쿠킹이 없으면 NOT RUN(2)이다.
uint32 CheckHudUiOnlyInput() noexcept {
    if (!RunsOnMainScreenGraphics("UI-only input keeps keys from the pawn")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: UI-only input keeps keys from the pawn (no TestContent "
               "cook)\n");
        return 2;
    }

    String assignment(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View())) {
        printf("  [FAIL] engine host: UI-only input keeps keys from the pawn (could not build the "
               "arguments)\n");
        return 1;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", HudInputFrames);
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8},
        {"--window", 8},
        {"--no-splash", 11},
        {"--frames", 8},
        {frames, framesText.ByteCount()},
        MainScreenGraphicsArgument(),
        {"--ignore-input", 14},
        {"--fixed-frame-delta", 19},
        {"--hud", 5},
        {"--hud-ui-only-until-frame", 25},
        {HudInputUiOnlyUntil, sizeof(HudInputUiOnlyUntil) - 1},
        {"--inject-key-at-frame", 21},
        {HudInputUiKeyFrame, sizeof(HudInputUiKeyFrame) - 1},
        {"--inject-key-at-frame", 21},
        {HudInputGameKeyFrame, sizeof(HudInputGameKeyFrame) - 1},
        {assignment.CStr(), assignment.View().ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    if (child.unsupported) {
        printf("  [NOT RUN] engine host: UI-only input keeps keys from the pawn (this platform "
               "cannot start processes)\n");
        return 2;
    }

    const uint32 received =
        CountSandboxHudLines(child.stderrText, "[Info][Sandbox.Game] Pawn received key W");
    const bool clean =
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool passed = child.exited && child.code == 0 && received == 1 && clean;
    printf("  [%s] engine host: UI-only input keeps keys from the pawn and GameOnly passes them "
           "(pawn key lines %u of 1, %s)\n",
           passed ? "PASS" : "FAIL", received, MainScreenGraphics());
    if (!passed) {
        printf("    exit %u, no error lines %d, stderr:\n%.*s\n", child.code, clean ? 1 : 0,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    return passed ? 0u : 1u;
}

uint32 RunMaterialShowcaseSelfTest() noexcept {
    const uint32 showcase = CheckMaterialShowcase();
    const uint32 tunnel = CheckMaterialShowcaseTunnelExposure();
    const uint32 hdri = CheckHdriSky();
    return showcase == 1 || tunnel == 1 || hdri == 1 ? 1u : showcase;
}

// 일시 정지 메뉴 검사(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6a 4항)의
// 프레임 상한과 주입이다(준비 프레임 R 기준). 흐름 실행: Start → DPadDown → South(설정 화면) →
// South(InvertLook 켬) → East(메뉴로) → East(메뉴 닫힘). 캡처 실행: Start → DPadDown 뒤 찍는다.
constexpr uint32 PauseMenuFrames = 480;
constexpr const char* const PauseMenuFlowInjections[] = {"2:Start",  "6:DPadDown", "10:South",
                                                         "14:South", "18:East",    "22:East"};
constexpr const char PauseMenuFlowCaptureAfter[] = "26";
constexpr const char* const PauseMenuShotInjections[] = {"2:Start", "6:DPadDown"};
constexpr const char PauseMenuShotCaptureAfter[] = "10";
// 흐름 실행의 기대 로그 줄(순서대로)과 나오면 안 되는 줄이다.
constexpr StringView PauseMenuFlowLines[] = {
    "[Info][Sandbox.Menu] The pause menu is active",
    "[Info][Sandbox.Menu] The pad settings are active (invert look false)",
    "[Info][Sandbox.Menu] Invert look is true", "[Info][Sandbox.Menu] The pause menu is active",
    "[Info][Sandbox.Menu] The pause menu is closed"};
constexpr StringView PauseMenuResumeLine = "[Info][Sandbox.Menu] Resume is clicked";
// 자식 인자 수의 상한이다(고정 인자 + 주입 둘씩).
constexpr usize PauseMenuMaxArguments = 48;

// lines가 text에 이 순서로 나오는지다(앞 줄 다음부터 찾는다).
bool SandboxLinesInOrder(StringView text, Span<const StringView> lines) noexcept {
    usize from = 0;
    for (const StringView line : lines) {
        const usize found = text.Find(line, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromStart, from);
        if (found == StringView::NotFound) {
            return false;
        }

        from = found + line.ByteCount();
    }

    return true;
}

// HUD 위 화면 자식 실행 하나다(일시 정지 메뉴·inventory·대화 견본): HUD 창 엔진에 injections를 준비
// 프레임 기준으로 넣고 준비 뒤 captureAfter 프레임에 capture를 찍는다. extra가 비어 있지 않으면
// 인자 하나로 더하고, frameLimit은 준비되지 않을 때의 상한 프레임이다.
ChildRun RunPauseMenuChild(StringView root, StringView capture, Span<const char* const> injections,
                           StringView captureAfter, char* errorText, usize errorBytes,
                           StringView extra = {}, uint32 frameLimit = PauseMenuFrames) noexcept {
    SystemAllocator allocator;
    String assignment(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root)) {
        return ChildRun{};
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", frameLimit);
    platform::ProcessArgument arguments[PauseMenuMaxArguments] = {
        {"--engine", 8},
        {"--window", 8},
        {"--no-splash", 11},
        {"--frames", 8},
        {frames, framesText.ByteCount()},
        MainScreenGraphicsArgument(),
        {"--ignore-input", 14},
        {"--fixed-frame-delta", 19},
        {"--hud", 5},
        {"--capture", 9},
        {capture.Data(), capture.ByteCount()},
        {"--capture-after-hud-ready", 25},
        {captureAfter.Data(), captureAfter.ByteCount()},
        {assignment.CStr(), assignment.View().ByteCount()}};
    usize count = 14;
    if (!extra.IsEmpty()) {
        arguments[count++] = {extra.Data(), extra.ByteCount()};
    }

    for (const char* injection : injections) {
        if (count + 2 > PauseMenuMaxArguments) {
            return ChildRun{};
        }

        arguments[count++] = {"--inject-pad-after-hud-ready", 28};
        arguments[count++] = {injection, StringView(injection).ByteCount()};
    }

    return RunChild(Span<const platform::ProcessArgument>(arguments, count), errorText, errorBytes);
}

// HUD를 내릴 때 남기는 캐시 재사용 줄과, 한 번도 재사용하지 못했을 때의
// 줄이다(SandboxGameHud::Hide).
constexpr StringView HudPaintCacheLine = "[Info][Sandbox.Hud] Game HUD paint cache: ";
constexpr StringView HudPaintCacheUnusedLine =
    "[Info][Sandbox.Hud] Game HUD paint cache: 0 branches";

// 일시 정지 메뉴 검사다(UG6a 4항): TestContent 쿠킹으로 HUD 창 엔진을 패드 주입으로 돌려, 흐름
// 실행은 메뉴 열기·설정 화면·체크·뒤로 두 번의 로그 순서와 Resume 클릭이 없음(초점이 Settings로
// 옮겨졌다)을, 캡처 실행은 메뉴가 열린 채 찍힌 캡처(SandboxPauseMenu.png — 그림은 사람이 본다)를
// 본다. 쿠킹이 없으면 NOT RUN(2), 실패 수(0·1)다.
uint32 CheckSandboxPauseMenu() noexcept {
    if (!RunsOnMainScreenGraphics("sandbox pause menu")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: sandbox pause menu (no TestContent cook)\n");
        return 2;
    }

    String flowCapture(allocator);
    String shotCapture(allocator);
    if (!flowCapture.TryAppend(root.View()) ||
        !flowCapture.TryAppend("/../../SandboxPauseMenuFlow.png") ||
        !shotCapture.TryAppend(root.View()) ||
        !shotCapture.TryAppend("/../../SandboxPauseMenu.png")) {
        printf("  [FAIL] engine host: sandbox pause menu (could not build the arguments)\n");
        return 1;
    }

    static char errorText[SelfTestOutputBytes];
    const ChildRun flow = RunPauseMenuChild(
        root.View(), flowCapture.View(), Span<const char* const>(PauseMenuFlowInjections),
        PauseMenuFlowCaptureAfter, errorText, sizeof(errorText));
    if (flow.unsupported) {
        printf("  [NOT RUN] engine host: sandbox pause menu (this platform cannot start "
               "processes)\n");
        return 2;
    }

    const bool flowClean =
        flow.exited && flow.code == 0 &&
        !flow.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool ordered = SandboxLinesInOrder(flow.stderrText, PauseMenuFlowLines);
    const bool noResume =
        !flow.stderrText.Contains(PauseMenuResumeLine, StringComparison::CaseSensitive);
    // 메뉴를 여닫는 동안 HUD의 고정 부분은 다시 기록하지 않고 옮겨 쓴다(53.10.5절 1항).
    const bool reused =
        flow.stderrText.Contains(HudPaintCacheLine, StringComparison::CaseSensitive) &&
        !flow.stderrText.Contains(HudPaintCacheUnusedLine, StringComparison::CaseSensitive);
    const bool flowPassed = flowClean && ordered && noResume && reused;
    printf("  [%s] engine host: sandbox pause menu opens with the pad, moves the focus, toggles "
           "the pad setting and goes back twice (%s)\n",
           flowPassed ? "PASS" : "FAIL", MainScreenGraphics());
    if (!flowPassed) {
        printf(
            "    exit %u, no error lines %d, lines in order %d, no resume %d, HUD cache reused %d, "
            "stderr:\n%.*s\n",
            flow.code, flowClean ? 1 : 0, ordered ? 1 : 0, noResume ? 1 : 0, reused ? 1 : 0,
            static_cast<int>(flow.stderrText.ByteCount()), flow.stderrText.Data());
        return 1;
    }

    const ChildRun shot = RunPauseMenuChild(
        root.View(), shotCapture.View(), Span<const char* const>(PauseMenuShotInjections),
        PauseMenuShotCaptureAfter, errorText, sizeof(errorText));
    raster::DecodeResult decoded(allocator);
    const bool captured =
        shot.exited && shot.code == 0 && LoadPng(allocator, shotCapture.CStr(), decoded);
    const bool open =
        shot.stderrText.Contains(PauseMenuFlowLines[0], StringComparison::CaseSensitive);
    const bool shotClean =
        !shot.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool shotPassed = captured && open && shotClean;
    printf("  [%s] engine host: sandbox pause menu capture with the menu open (%s)\n",
           shotPassed ? "PASS" : "FAIL", shotCapture.CStr());
    if (!shotPassed) {
        printf("    exit %u, captured %d, menu log %d, no error lines %d, stderr:\n%.*s\n",
               shot.code, captured ? 1 : 0, open ? 1 : 0, shotClean ? 1 : 0,
               static_cast<int>(shot.stderrText.ByteCount()), shot.stderrText.Data());
        return 1;
    }

    return 0;
}

// inventory 검사(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 UH3e4)의
// 주입이다(준비 프레임 R 기준). 흐름 실행: Back(열기) → DPadDown 다섯(번호 5) → South(사용) →
// LeftShoulder(타일 보기) → East(닫기). 캡처 실행: 열고 두 칸 내린 채 찍는다.
constexpr const char* const InventoryFlowInjections[] = {
    "2:Back",      "8:DPadDown", "12:DPadDown",     "16:DPadDown", "20:DPadDown",
    "24:DPadDown", "28:South",   "32:LeftShoulder", "40:East"};
constexpr const char InventoryFlowCaptureAfter[] = "46";
constexpr const char* const InventoryShotInjections[] = {"2:Back", "8:DPadDown", "12:DPadDown"};
constexpr const char InventoryShotCaptureAfter[] = "18";
// 흐름 실행의 기대 로그 줄이다(순서대로 — 앞뒤 두 "uses" 줄의 엔트리 수는 따로 본다).
constexpr StringView InventoryRowsLine = "[Info][InventorySample] Rows uses ";
constexpr StringView InventoryTilesLine = "[Info][InventorySample] Tiles uses ";
constexpr StringView InventoryFlowLines[] = {"[Info][InventorySample] Inventory opened (view Rows)",
                                             "[Info][InventorySample] Used item 5: quantity 6 -> 5",
                                             InventoryRowsLine,
                                             "[Info][InventorySample] Inventory view Tiles",
                                             InventoryTilesLine,
                                             "[Info][InventorySample] Inventory closed"};
// 화면 하나에 필요한 엔트리 Widget 수의 상한이다(가상화 — 항목은 1만이다).
constexpr uint64 InventoryMaxEntries = 200;

// line 뒤의 `{엔트리 수} entries for {항목 수} items`를 읽어 엔트리가 1 이상 InventoryMaxEntries
// 이하이고 항목이 SandboxInventoryItemCount인지 본다. entries에 읽은 엔트리 수를 준다.
bool InventoryEntriesAreVirtual(StringView log, StringView line, uint64& entries) noexcept {
    const usize at = log.Find(line, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return false;
    }

    const StringView rest =
        log.SliceBytes(at + line.ByteCount(), log.ByteCount() - at - line.ByteCount());
    usize digits = 0;
    entries = 0;
    while (digits < rest.ByteCount() && digits < 9 && rest.Data()[digits] >= '0' &&
           rest.Data()[digits] <= '9') {
        entries = entries * 10 + static_cast<uint64>(rest.Data()[digits] - '0');
        ++digits;
    }

    char expected[64];
    FixedStringBuilder text{Span<char>(expected)};
    return digits != 0 && entries != 0 && entries <= InventoryMaxEntries &&
           text.TryAppendFormat(" entries for {} items", SandboxInventoryItemCount) &&
           rest.SliceBytes(digits, rest.ByteCount() - digits)
               .StartsWith(text.View(), StringComparison::CaseSensitive);
}

// inventory 검사다(UH3e4): TestContent 쿠킹으로 HUD 창 엔진을 패드 주입으로 돌려, 흐름 실행은
// 열기·초점 이동·사용(HUD 화면 스택 위 ViewModel 결합)·보기 전환·닫기의 로그 순서와 엔트리 수가
// 화면 분량인지(1만 항목)를, 캡처 실행은 열린 채 찍힌 캡처(SandboxInventory.png — 그림은 사람이
// 본다)를 본다. 쿠킹이 없으면 NOT RUN(2), 실패 수(0·1)다.
uint32 CheckSandboxInventory() noexcept {
    if (!RunsOnMainScreenGraphics("sandbox inventory")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: sandbox inventory (no TestContent cook)\n");
        return 2;
    }

    String flowCapture(allocator);
    String shotCapture(allocator);
    if (!flowCapture.TryAppend(root.View()) ||
        !flowCapture.TryAppend("/../../SandboxInventoryFlow.png") ||
        !shotCapture.TryAppend(root.View()) ||
        !shotCapture.TryAppend("/../../SandboxInventory.png")) {
        printf("  [FAIL] engine host: sandbox inventory (could not build the arguments)\n");
        return 1;
    }

    static char errorText[SelfTestOutputBytes];
    const ChildRun flow = RunPauseMenuChild(
        root.View(), flowCapture.View(), Span<const char* const>(InventoryFlowInjections),
        InventoryFlowCaptureAfter, errorText, sizeof(errorText));
    if (flow.unsupported) {
        printf("  [NOT RUN] engine host: sandbox inventory (this platform cannot start "
               "processes)\n");
        return 2;
    }

    const bool flowClean =
        flow.exited && flow.code == 0 &&
        !flow.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool ordered = SandboxLinesInOrder(flow.stderrText, InventoryFlowLines);
    uint64 rows = 0;
    uint64 tiles = 0;
    const bool rowsVirtual = InventoryEntriesAreVirtual(flow.stderrText, InventoryRowsLine, rows);
    const bool tilesVirtual =
        InventoryEntriesAreVirtual(flow.stderrText, InventoryTilesLine, tiles);
    const bool flowPassed = flowClean && ordered && rowsVirtual && tilesVirtual;
    printf("  [%s] engine host: sandbox inventory opens with the pad, uses item 5, switches to "
           "tiles and closes (%llu row and %llu tile entries for %u items, %s)\n",
           flowPassed ? "PASS" : "FAIL", static_cast<unsigned long long>(rows),
           static_cast<unsigned long long>(tiles), static_cast<uint32>(SandboxInventoryItemCount),
           MainScreenGraphics());
    if (!flowPassed) {
        printf("    exit %u, no error lines %d, lines in order %d, stderr:\n%.*s\n", flow.code,
               flowClean ? 1 : 0, ordered ? 1 : 0, static_cast<int>(flow.stderrText.ByteCount()),
               flow.stderrText.Data());
        return 1;
    }

    const ChildRun shot = RunPauseMenuChild(
        root.View(), shotCapture.View(), Span<const char* const>(InventoryShotInjections),
        InventoryShotCaptureAfter, errorText, sizeof(errorText));
    raster::DecodeResult decoded(allocator);
    const bool captured =
        shot.exited && shot.code == 0 && LoadPng(allocator, shotCapture.CStr(), decoded);
    const bool open =
        shot.stderrText.Contains(InventoryFlowLines[0], StringComparison::CaseSensitive);
    const bool shotClean =
        !shot.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool shotPassed = captured && open && shotClean;
    printf("  [%s] engine host: sandbox inventory capture with the screen open (%s)\n",
           shotPassed ? "PASS" : "FAIL", shotCapture.CStr());
    if (!shotPassed) {
        printf("    exit %u, captured %d, inventory log %d, no error lines %d, stderr:\n%.*s\n",
               shot.code, captured ? 1 : 0, open ? 1 : 0, shotClean ? 1 : 0,
               static_cast<int>(shot.stderrText.ByteCount()), shot.stderrText.Data());
        return 1;
    }

    return 0;
}

// 대화 견본 검사(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 19항) 하나의
// 값이다. 견본은 준비 프레임 R에 열리므로 주입 프레임이 대사·자막 시간과 같은 기준이다.
struct ConversationCheck {
    // 출력에 쓰는 이름과 `--conversation` 인자다.
    const char* name;
    StringView argument;
    // 흐름 실행의 주입·캡처 프레임과, 순서대로 나와야 하는 줄·나오면 안 되는 줄이다.
    Span<const char* const> flowInjections;
    StringView flowCaptureAfter;
    Span<const StringView> lines;
    StringView absent;
    // 캡처 실행의 주입·캡처 프레임이다(그림은 사람이 아니라 만든 쪽이 직접 본다).
    Span<const char* const> shotInjections;
    StringView shotCaptureAfter;
    // 캡처 파일 이름이다(쿠킹 루트 두 단계 위에 쓴다).
    const char* flowCapture;
    const char* shotCapture;
};

// 자막은 6초를 흘려야 하므로 상한을 넉넉히 둔다.
constexpr uint32 ConversationFrames = 960;

// 대화: 0번을 건너뛰고 다음으로 → 1번은 끝까지 기다렸다가 다음으로 → 2번을 건너뛰고 둘째 선택지 →
// 4번을 건너뛰고 끝낸다.
constexpr const char* const DialogueFlowInjections[] = {"4:South",   "10:South",     "110:South",
                                                        "116:South", "124:DPadDown", "130:South",
                                                        "136:South", "142:South"};
constexpr StringView DialogueFlowLines[] = {
    "[Info][ConversationSample] Dialogue started with 5 lines",
    "[Info][ConversationSample] Line 0 started",
    "[Info][ConversationSample] Line 0 skipped to the end",
    "[Info][ConversationSample] Line 1 started",
    "[Info][ConversationSample] Line 1 is fully shown",
    "[Info][ConversationSample] Line 2 started",
    "[Info][ConversationSample] Line 2 skipped to the end",
    "[Info][ConversationSample] Line 2: chose 1",
    "[Info][ConversationSample] Line 4 started",
    "[Info][ConversationSample] Line 4 skipped to the end",
    "[Info][ConversationSample] Dialogue finished"};
constexpr const char* const DialogueShotInjections[] = {"4:South", "10:South", "110:South",
                                                        "116:South", "124:DPadDown"};
// 채팅: 쓰다 만 글자를 보내기 버튼으로 보내고, 빈 입력란에서 한 번 더 눌러도 보내지 않으며, 닫는다.
constexpr const char* const ChatFlowInjections[] = {"4:DPadRight", "10:South", "16:DPadRight",
                                                    "22:South", "30:East"};
constexpr StringView ChatFlowLines[] = {
    "[Info][ConversationSample] Chat opened with 3 messages",
    "[Info][ConversationSample] Message sent, 4 messages",
    "[Info][ConversationSample] Nothing to send, the message is empty",
    "[Info][ConversationSample] Chat closed with 4 messages"};
constexpr const char* const ChatShotInjections[] = {"4:DPadRight", "10:South"};
// 자막: 이어지는 두 줄, 밀리는 낮은 우선순위(2 → 3), 함께 보이는 다른 종류(4), 뜨지 않는 5번이다.
constexpr StringView SubtitleFlowLines[] = {
    "[Info][ConversationSample] Subtitle reel started with 6 cues",
    "[Info][ConversationSample] Subtitle 0 is visible as subtitle",
    "[Info][ConversationSample] Subtitle 1 is visible as subtitle",
    "[Info][ConversationSample] Subtitle 2 is visible as subtitle",
    "[Info][ConversationSample] Subtitle 4 is visible as closed caption",
    "[Info][ConversationSample] Subtitle 3 is visible as subtitle",
    "[Info][ConversationSample] Subtitle reel finished"};

constexpr ConversationCheck ConversationChecks[] = {
    {"dialogue skips, advances, takes the second choice and finishes with the pad",
     "--conversation=dialogue", DialogueFlowInjections, "150", DialogueFlowLines,
     "[Info][ConversationSample] Line 3 started", DialogueShotInjections, "130",
     "/../../SandboxDialogueFlow.png", "/../../SandboxDialogue.png"},
    {"chat sends the draft once with the send button and closes with the pad",
     "--conversation=chat", ChatFlowInjections, "36", ChatFlowLines,
     "[Info][ConversationSample] Message sent, 5 messages", ChatShotInjections, "18",
     "/../../SandboxChatFlow.png", "/../../SandboxChat.png"},
    {"subtitles appear in order, by priority and by type", "--conversation=subtitles",
     Span<const char* const>(), "390", SubtitleFlowLines,
     "[Info][ConversationSample] Subtitle 5 is visible", Span<const char* const>(), "270",
     "/../../SandboxSubtitlesFlow.png", "/../../SandboxSubtitles.png"}};

// 견본이 떠 있는 캡처와 닫힌 뒤 캡처가 이만큼은 달라야 견본이 화면에 그려진 것이다. 장면은 고정
// 시간으로 돌아 두 캡처의 배경이 같다(채널 차이 4 이하).
constexpr int32 ConversationPixelTolerance = 32;
constexpr uint64 ConversationMinimumPixels = 500;

// 크기와 형식이 같은 두 그림에서 채널 차이가 tolerance를 넘는 화소 수다. 크기나 형식이 다르면
// 0이다.
uint64 CountDifferentPixels(const raster::RasterImage& a, const raster::RasterImage& b,
                            int32 tolerance) noexcept {
    if (a.width != b.width || a.height != b.height || a.format != raster::PixelFormat::RGBA8 ||
        b.format != raster::PixelFormat::RGBA8) {
        return 0;
    }

    uint64 different = 0;
    const usize pixels = usize{a.width} * a.height;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        for (usize channel = 0; channel < 3; ++channel) {
            const int32 delta = static_cast<int32>(a.pixels[pixel * 4 + channel]) -
                                static_cast<int32>(b.pixels[pixel * 4 + channel]);
            if (delta > tolerance || delta < -tolerance) {
                ++different;
                break;
            }
        }
    }

    return different;
}

// 대화 견본 하나를 흐름 실행과 캡처 실행으로 본다. 로그만으로는 그려졌는지 알 수 없으므로(자막은
// 자막 목록만 있어도 순서 로그가 나온다) 두 캡처의 그림도 견준다. 실패 수(0·1)나 NOT RUN(2)이다.
uint32 CheckConversation(StringView root, const ConversationCheck& check) noexcept {
    SystemAllocator allocator;
    String flowCapture(allocator);
    String shotCapture(allocator);
    if (!flowCapture.TryAppend(root) || !flowCapture.TryAppend(check.flowCapture) ||
        !shotCapture.TryAppend(root) || !shotCapture.TryAppend(check.shotCapture)) {
        printf("  [FAIL] engine host: sandbox %s (could not build the arguments)\n", check.name);
        return 1;
    }

    static char errorText[SelfTestOutputBytes];
    const ChildRun flow =
        RunPauseMenuChild(root, flowCapture.View(), check.flowInjections, check.flowCaptureAfter,
                          errorText, sizeof(errorText), check.argument, ConversationFrames);
    if (flow.unsupported) {
        printf("  [NOT RUN] engine host: sandbox %s (this platform cannot start processes)\n",
               check.name);
        return 2;
    }

    const bool flowClean =
        flow.exited && flow.code == 0 &&
        !flow.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const bool ordered = SandboxLinesInOrder(flow.stderrText, check.lines);
    const bool absent = !flow.stderrText.Contains(check.absent, StringComparison::CaseSensitive);
    const bool flowPassed = flowClean && ordered && absent;
    printf("  [%s] engine host: sandbox %s (%s)\n", flowPassed ? "PASS" : "FAIL", check.name,
           MainScreenGraphics());
    if (!flowPassed) {
        printf("    exit %u, no error lines %d, lines in order %d, no unexpected line %d, "
               "stderr:\n%.*s\n",
               flow.code, flowClean ? 1 : 0, ordered ? 1 : 0, absent ? 1 : 0,
               static_cast<int>(flow.stderrText.ByteCount()), flow.stderrText.Data());
        return 1;
    }

    const ChildRun shot =
        RunPauseMenuChild(root, shotCapture.View(), check.shotInjections, check.shotCaptureAfter,
                          errorText, sizeof(errorText), check.argument, ConversationFrames);
    raster::DecodeResult decoded(allocator);
    raster::DecodeResult closed(allocator);
    const bool captured = shot.exited && shot.code == 0 &&
                          LoadPng(allocator, shotCapture.CStr(), decoded) &&
                          LoadPng(allocator, flowCapture.CStr(), closed);
    const bool shotClean =
        !shot.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    const uint64 drawnPixels =
        captured ? CountDifferentPixels(decoded.image, closed.image, ConversationPixelTolerance)
                 : 0;
    const bool shotPassed = captured && shotClean && drawnPixels >= ConversationMinimumPixels;
    printf("  [%s] engine host: sandbox conversation capture shows the sample (%llu pixels differ "
           "from the closed sample, %s)\n",
           shotPassed ? "PASS" : "FAIL", static_cast<unsigned long long>(drawnPixels),
           shotCapture.CStr());
    if (!shotPassed) {
        printf("    exit %u, captured %d, no error lines %d, stderr:\n%.*s\n", shot.code,
               captured ? 1 : 0, shotClean ? 1 : 0, static_cast<int>(shot.stderrText.ByteCount()),
               shot.stderrText.Data());
        return 1;
    }

    return 0;
}

// 대화 견본 검사다(UH4d): TestContent 쿠킹으로 대화·채팅·자막을 차례로 돌린다. 쿠킹이 없으면
// NOT RUN(2), 하나라도 실패하면 1이다.
uint32 CheckSandboxConversations() noexcept {
    if (!RunsOnMainScreenGraphics("sandbox conversations")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: sandbox conversations (no TestContent cook)\n");
        return 2;
    }

    uint32 result = 0;
    for (const ConversationCheck& check : ConversationChecks) {
        const uint32 checked = CheckConversation(root.View(), check);
        result = checked == 1 || result == 1 ? 1 : math::Max(result, checked);
    }

    return result;
}

// HUD 화소 검사(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6b 3항)의 값이다.
// 기준은 UiDemo `--pixel-check` 장면 SandboxHud의 기준 이미지(쿠킹 루트 기준 상대 경로)이고,
// 동작 표시줄 자리(오른쪽 아래 — UiDemo에는 플레이어가 없어 빈다)는 대조에서 뺀다.
constexpr const char SandboxHudPixelReferenceFromCook[] =
    "/../../../../../UiDemo/Content/PixelReference/SandboxHud.png";
constexpr const char SandboxHudPixelCaptureFromCook[] = "/../../SandboxHudOnly.png";
constexpr double SandboxHudPixelBarLeft = 0.6;
constexpr double SandboxHudPixelBarTop = 0.8;
// 하드웨어 D3D12와 기준 장치(D3D11 WARP)의 채널 차이 상한이다(49장 다른 장치 허용치에서 시작 —
// 잰 값은 51.10절 UG6b 결과).
constexpr int32 SandboxHudPixelTolerance = 4;

// HUD 화소 검사다(UG6b 3항): TestContent 쿠킹으로 `--hud --hud-only` 창 엔진을 표시줄 준비 gate로
// 찍어, 캡처가 UiDemo 기준 이미지와 표시줄 자리 밖에서 허용치 안인지 본다. 쿠킹이 없으면 NOT
// RUN(2), 실패 수(0·1)다.
uint32 CheckSandboxHudPixels() noexcept {
    if (!RunsOnMainScreenGraphics("sandbox HUD pixels")) {
        return 2;
    }

    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: sandbox HUD pixels (no TestContent cook)\n");
        return 2;
    }

    String assignment(allocator);
    String capture(allocator);
    String reference(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View()) ||
        !capture.TryAppend(root.View()) || !capture.TryAppend(SandboxHudPixelCaptureFromCook) ||
        !reference.TryAppend(root.View()) ||
        !reference.TryAppend(SandboxHudPixelReferenceFromCook)) {
        printf("  [FAIL] engine host: sandbox HUD pixels (could not build the arguments)\n");
        return 1;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", SandboxHudFrames);
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8},
        {"--window", 8},
        {"--no-splash", 11},
        {"--frames", 8},
        {frames, framesText.ByteCount()},
        MainScreenGraphicsArgument(),
        {"--ignore-input", 14},
        {"--fixed-frame-delta", 19},
        {"--hud", 5},
        {"--hud-only", 10},
        {"--capture", 9},
        {capture.CStr(), capture.View().ByteCount()},
        {"--capture-after-hud-ready", 25},
        {SandboxHudCaptureAfter, sizeof(SandboxHudCaptureAfter) - 1},
        {assignment.CStr(), assignment.View().ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    if (child.unsupported) {
        printf("  [NOT RUN] engine host: sandbox HUD pixels (this platform cannot start "
               "processes)\n");
        return 2;
    }

    raster::DecodeResult actual(allocator);
    raster::DecodeResult expected(allocator);
    const bool captured =
        child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), actual);
    const bool referenced = LoadPng(allocator, reference.CStr(), expected);
    const bool clean =
        !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
    if (!captured || !referenced || !clean) {
        printf("  [FAIL] engine host: sandbox HUD pixels (exit %u, captured %d, reference %s read "
               "%d, no error lines %d — write the reference with UiDemo --pixel-check "
               "--write-reference on D3D11 WARP)\n%.*s\n",
               child.code, captured ? 1 : 0, reference.CStr(), referenced ? 1 : 0, clean ? 1 : 0,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
        return 1;
    }

    const raster::RasterImage& a = actual.image;
    const raster::RasterImage& b = expected.image;
    if (a.width != b.width || a.height != b.height || a.format != raster::PixelFormat::RGBA8 ||
        b.format != raster::PixelFormat::RGBA8) {
        printf("  [FAIL] engine host: sandbox HUD pixels (capture %ux%u, reference %ux%u, both "
               "must be RGBA8 of the same size)\n",
               a.width, a.height, b.width, b.height);
        return 1;
    }

    const uint32 barLeft = static_cast<uint32>(a.width * SandboxHudPixelBarLeft);
    const uint32 barTop = static_cast<uint32>(a.height * SandboxHudPixelBarTop);
    uint64 different = 0;
    int32 maxDifference = 0;
    uint32 firstX = 0;
    uint32 firstY = 0;
    for (uint32 y = 0; y < a.height; ++y) {
        for (uint32 x = 0; x < a.width; ++x) {
            if (x >= barLeft && y >= barTop) {
                continue;
            }

            const usize at = (usize{y} * a.width + x) * 4;
            int32 pixelDifference = 0;
            for (usize channel = 0; channel < 3; ++channel) {
                const int32 delta = static_cast<int32>(a.pixels[at + channel]) -
                                    static_cast<int32>(b.pixels[at + channel]);
                pixelDifference = math::Max(pixelDifference, delta < 0 ? -delta : delta);
            }

            maxDifference = math::Max(maxDifference, pixelDifference);
            if (pixelDifference > SandboxHudPixelTolerance) {
                if (different == 0) {
                    firstX = x;
                    firstY = y;
                }

                ++different;
            }
        }
    }

    const bool passed = different == 0;
    printf("  [%s] engine host: sandbox HUD pixels match the UiDemo SandboxHud reference outside "
           "the action bar (%llu pixels beyond tolerance %d, max color difference %d, first at "
           "%u,%u, %s)\n",
           passed ? "PASS" : "FAIL", static_cast<unsigned long long>(different),
           SandboxHudPixelTolerance, maxDifference, firstX, firstY, MainScreenGraphics());
    return passed ? 0u : 1u;
}

// 월드 패널 검사(Docs/Design/UiToolkit 53.11.7절 UH6e4)의 상한 프레임과, 준비 뒤 캡처까지의 프레임
// 수다(누름은 R+3에 끝나고, 나머지는 램프 색이 시간 누적 안티앨리어싱에 자리 잡을 시간이다).
constexpr uint32 WorldPanelFrames = 480;
constexpr const char WorldPanelCaptureAfter[] = "16";
constexpr int32 WorldPanelLampRadius = 6;
constexpr StringView WorldPanelReadyLine = "The world panel is ready: button at ";
constexpr StringView WorldPanelLampMarker = "lamp at ";
constexpr StringView WorldPanelPressedLine =
    "[Info][Sandbox.WorldPanel] The world panel button was pressed (count 1)";

// 준비 줄에서 램프의 화면 자리를 읽는다. 줄이 없거나 숫자가 아니면 거짓이다.
bool ReadWorldPanelLamp(StringView log, int32& x, int32& y) noexcept {
    const usize line = log.Find(WorldPanelReadyLine, StringComparison::CaseSensitive);
    if (line == StringView::NotFound) {
        return false;
    }

    const usize at = log.Find(WorldPanelLampMarker, StringComparison::CaseSensitive,
                              StringSearchDirection::FromStart, line);
    if (at == StringView::NotFound) {
        return false;
    }

    const usize first = at + WorldPanelLampMarker.ByteCount();
    const auto digitsFrom = [&](usize begin) noexcept {
        usize end = begin;
        while (end < log.ByteCount() && log.Data()[end] >= '0' && log.Data()[end] <= '9') {
            ++end;
        }

        return log.SliceBytes(begin, end - begin);
    };
    const StringView left = digitsFrom(first);
    const usize second = first + left.ByteCount() + 1;
    const StringView right = second < log.ByteCount() ? digitsFrom(second) : StringView{};
    const auto parsedX = TryParseUInt64(left);
    const auto parsedY = TryParseUInt64(right);
    if (!parsedX || !parsedY) {
        return false;
    }

    x = static_cast<int32>(parsedX.Value());
    y = static_cast<int32>(parsedY.Value());
    return true;
}

// 월드 패널 검사다(UH6e4): 게임 맵에 뜬 패널을 찍어 램프가 빨강인지, 마우스로 패널의 단추를 누른
// 실행은 누름 로그가 한 번이고 램프가 초록인지 본다. 누름은 창 입력과 같은 길을 지나고, 캡처는
// 누른 뒤 여러 프레임이 지난 그림이다. 장치와 렌더 경로마다 돈다. 캡처는
// `<TestContent>/Saved/SandboxWorldPanel-<이름>.png`로 남긴다. 쿠킹이 없으면 NOT RUN(2), 실패가
// 있으면 1이다.
uint32 CheckSandboxWorldPanel() noexcept {
    struct Run {
        const char* name;
        const char* graphics;
        // 더하는 설정이다(없으면 null).
        const char* setting;
        bool press;
        // 장치가 없는 기계에서는 건너뛴다.
        bool optional;
    };
    const Run listed[] = {
        {"d3d12-off", "--graphics=d3d12", nullptr, false, false},
        {"d3d12", "--graphics=d3d12", nullptr, true, false},
        {"d3d12-deferred", "--graphics=d3d12", "--set=render.path=1", true, false},
        {"d3d11", "--graphics=d3d11", nullptr, true, false},
        {"vulkan", "--graphics=vulkan", nullptr, true, true}};
    SystemAllocator allocator;
    String root(allocator);
    if (!FindTestContentCook(root)) {
        printf("  [NOT RUN] engine host: sandbox world panel (no TestContent cook)\n");
        return 2;
    }

    String assignment(allocator);
    if (!assignment.TryAppend("--set=asset.cooked_root=") || !assignment.TryAppend(root.View())) {
        printf("  [FAIL] engine host: sandbox world panel (could not build the arguments)\n");
        return 1;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", WorldPanelFrames);
    static char errorText[SelfTestOutputBytes];
    bool failed = false;
    for (Run run : listed) {
        const ListedScreenRun here = ResolveListedScreenRun(run.name, run.graphics);
        run.name = here.name;
        run.graphics = here.graphics;
        if (here.skipReason != nullptr) {
            printf("  [NOT RUN] engine host: sandbox world panel %s (%s)\n", run.name,
                   here.skipReason);
            continue;
        }

        String capture(allocator);
        if (!capture.TryAppend(root.View()) || !capture.TryAppend("/../../SandboxWorldPanel-") ||
            !capture.TryAppend(run.name) || !capture.TryAppend(".png")) {
            printf("  [FAIL] engine host: sandbox world panel (could not build the arguments)\n");
            return 1;
        }

        platform::ProcessArgument arguments[17] = {
            {"--engine", 8},
            {"--window", 8},
            {"--no-splash", 11},
            {"--frames", 8},
            {frames, framesText.ByteCount()},
            {run.graphics, StringView(run.graphics).ByteCount()},
            {"--ignore-input", 14},
            {"--fixed-frame-delta", 19},
            {"--world-panel", 13},
            {"--capture", 9},
            {capture.CStr(), capture.View().ByteCount()},
            {"--capture-after-hud-ready", 25},
            {WorldPanelCaptureAfter, sizeof(WorldPanelCaptureAfter) - 1},
            {assignment.CStr(), assignment.View().ByteCount()}};
        usize count = 14;
        if (run.setting != nullptr) {
            arguments[count++] = {run.setting, StringView(run.setting).ByteCount()};
        }

        if (run.press) {
            arguments[count++] = {"--press-world-panel", 19};
        }

        const ChildRun child = RunChild(Span<const platform::ProcessArgument>(arguments, count),
                                        errorText, sizeof(errorText));
        if (child.unsupported) {
            printf("  [NOT RUN] engine host: sandbox world panel (this platform cannot start "
                   "processes)\n");
            return 2;
        }

        int32 lampX = 0;
        int32 lampY = 0;
        const bool ready = ReadWorldPanelLamp(child.stderrText, lampX, lampY);
        // 화면을 시작했다는 줄조차 없으면 이 장치를 열지 못한 것이다. 시작한 뒤의 실패는 결함이다.
        const bool started = child.stderrText.Contains(StringView("Screen rendering started"),
                                                       StringComparison::CaseSensitive);
        if (run.optional && !started && child.exited && child.code != 0) {
            printf("  [NOT RUN] engine host: sandbox world panel %s (exit %u — the backend may be "
                   "missing on this machine)\n",
                   run.name, child.code);
            continue;
        }

        raster::DecodeResult decoded(allocator);
        const bool captured =
            child.exited && child.code == 0 && LoadPng(allocator, capture.CStr(), decoded);
        const bool clean =
            !child.stderrText.Contains(StringView("[Error]"), StringComparison::CaseSensitive);
        const bool pressed =
            CountSandboxHudLines(child.stderrText, WorldPanelPressedLine) == (run.press ? 1u : 0u);
        double lamp[3] = {};
        if (ready && captured) {
            SandboxHudChannels(decoded.image, lampX, lampY, WorldPanelLampRadius, lamp);
        }

        const bool colored = SandboxHudChannelLeads(lamp, run.press ? 1 : 0);
        const bool passed = ready && captured && clean && pressed && colored;
        printf("  [%s] engine host: sandbox world panel %s shows a %s lamp (%.0f %.0f %.0f at "
               "%d,%d)%s\n",
               passed ? "PASS" : "FAIL", run.name, run.press ? "green" : "red", lamp[0], lamp[1],
               lamp[2], lampX, lampY, run.press ? " after its button is clicked in the scene" : "");
        if (!passed) {
            printf("    exit %u, ready %d, captured %d, no error lines %d, press log %d, "
                   "stderr:\n%.*s\n",
                   child.code, ready ? 1 : 0, captured ? 1 : 0, clean ? 1 : 0, pressed ? 1 : 0,
                   static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
            failed = true;
        }
    }

    return failed ? 1u : 0u;
}

uint32 RunGameHudSelfTest() noexcept {
    const uint32 hud = CheckSandboxHud();
    const uint32 input = CheckHudUiOnlyInput();
    const uint32 menu = CheckSandboxPauseMenu();
    const uint32 inventory = CheckSandboxInventory();
    const uint32 conversations = CheckSandboxConversations();
    const uint32 pixels = CheckSandboxHudPixels();
    const uint32 panel = CheckSandboxWorldPanel();
    return hud == 1 || input == 1 || menu == 1 || inventory == 1 || conversations == 1 ||
                   pixels == 1 || panel == 1
               ? 1u
               : hud;
}

uint32 RunEngineHostSelfTest() noexcept {
    // 이 창 시험만 고른 실행이다(--self-test-scenes, Renderer 22.11절).
    if (SelectsMaterialScenes() && MaterialSceneSelected("FRAMEGENERATIONSCREEN")) {
        return CheckFrameGenerationScreen() == 1 ? 1u : 0u;
    }

    char frames[24];
    FixedStringBuilder framesText{Span<char>(frames)};
    (void)framesText.TryAppendFormat("{}", SelfTestFrames);
    const platform::ProcessArgument arguments[] = {
        {"--engine", 8}, {"--frames", 8}, {frames, framesText.ByteCount()}};
    static char errorText[SelfTestOutputBytes];
    const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
    // 엔진 호스트 검사는 모두 자기 실행 파일을 자식으로 띄운다. 띄울 수 없는 플랫폼에서는 실패가
    // 아니라 실행하지 않은 검사다.
    if (child.unsupported) {
        printf("  [NOT RUN] engine host: child process checks (this platform cannot start "
               "processes)\n");
        return 0;
    }

    const char* const expected[] = {
        "[Info][Engine] Engine initialized with ",
        "[Info][RenderBase] Engine shader types are frozen: ",
        "[Info][Gameplay] Opened world Main",
        "[Info][Sandbox.Game] Pawn possessed by the local player",
        "[Info][Engine] Engine run finished after 3 frames: MaxFrames",
        "[Info][Engine] Engine shutting down with 1 worlds after 3 frames",
        "[Info][Engine] Engine shut down"};
    bool passed = child.exited && child.code == 0;
    for (const char* line : expected) {
        passed =
            passed && child.stderrText.Contains(StringView(line), StringComparison::CaseSensitive);
    }

    printf("  [%s] engine host: --engine --frames 3 logs start, run finished and shutdown\n",
           passed ? "PASS" : "FAIL");
    if (!passed) {
        printf("    exit %u, stderr:\n%.*s\n", child.code,
               static_cast<int>(child.stderrText.ByteCount()), child.stderrText.Data());
    }

    const bool configured = CheckConfiguredFileLogging();
    printf("  [%s] engine host: --config switches to sync and writes the log file\n",
           configured ? "PASS" : "FAIL");
#if SANDBOX_TRACE_ANALYSIS
    const bool traced = CheckTraceLogRecords();
    printf("  [%s] engine host: --trace=default writes log records into the trace file\n",
           traced ? "PASS" : "FAIL");
#else
    // Release는 Developer 모듈(TraceAnalysis)을 링크하지 않으므로 trace 파일을 읽지 않는다.
    const bool traced = true;
    printf("  [NOT RUN] engine host: trace file log records (TraceAnalysis is not linked in "
           "Release)\n");
#endif
    SystemAllocator allocator;
    const bool traits = CheckDeviceTraitsFromCaps(allocator);
    printf("  [%s] engine host: device caps become config device traits\n",
           traits ? "PASS" : "FAIL");
    const bool terminated = CheckTerminationRequestBridge();
    printf("  [%s] engine host: a termination request ends the engine run normally\n",
           terminated ? "PASS" : "FAIL");
    const int levelMap = CheckLevelMap(allocator);
    if (levelMap == 2) {
        printf("  [NOT RUN] engine host: --level (no TestContent cook — asset-cook "
               "--profile=Windows --project=Programs/Sandbox/TestContent)\n");
    } else {
        printf("  [%s] engine host: --level opens a cooked level as the main level\n",
               levelMap == 0 ? "PASS" : "FAIL");
    }

    const int windowLifecycle = CheckWindowLifecycle(allocator);
    if (windowLifecycle == 2) {
        printf(
            "  [NOT RUN] engine host: window lifecycle (no window backend or desktop session)\n");
    } else {
        printf("  [%s] engine host: a window is created, pumped, retitled and destroyed\n",
               windowLifecycle == 0 ? "PASS" : "FAIL");
    }

    const bool input = CheckInjectedInputReachesPawn();
    printf("  [%s] engine host: a queued key reaches the possessed pawn through the local player\n",
           input ? "PASS" : "FAIL");
    const uint32 shaderStep = CheckStartupShaderStep();
    printf("  [%s] engine host: the window run reports shader preparation as the Shaders startup "
           "step\n",
           shaderStep == 0   ? "PASS"
           : shaderStep == 2 ? "NOT RUN"
                             : "FAIL");
    const uint32 worldScreen = CheckWorldScreen();
    const uint32 streamedCornell = CheckStreamedCornellBox();
    const uint32 meshBatch = CheckMeshBatch();
    const uint32 textureStreaming = CheckTextureStreamingScreen();
    const uint32 frameGeneration = CheckFrameGenerationScreen();
    const uint32 showcase = CheckMaterialShowcase();
    const uint32 tunnel = CheckMaterialShowcaseTunnelExposure();
    const uint32 hdri = CheckHdriSky();
    const uint32 sandboxHud = CheckSandboxHud();
    const uint32 hudInput = CheckHudUiOnlyInput();
    return (sandboxHud == 1 ? 1u : 0u) + (hudInput == 1 ? 1u : 0u) + (showcase == 1 ? 1u : 0u) +
           (tunnel == 1 ? 1u : 0u) + (hdri == 1 ? 1u : 0u) + (passed ? 0u : 1u) +
           (configured ? 0u : 1u) + (traced ? 0u : 1u) + (traits ? 0u : 1u) +
           (terminated ? 0u : 1u) + (input ? 0u : 1u) + (shaderStep == 1 ? 1u : 0u) +
           (worldScreen == 1 ? 1u : 0u) + (streamedCornell == 1 ? 1u : 0u) +
           (meshBatch == 1 ? 1u : 0u) + (textureStreaming == 1 ? 1u : 0u) +
           (frameGeneration == 1 ? 1u : 0u) + (windowLifecycle == 1 ? 1u : 0u) +
           (levelMap == 1 ? 1u : 0u);
}

} // namespace sandbox
