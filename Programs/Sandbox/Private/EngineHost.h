#pragma once

#include "SandboxConversation.h"
#include "SandboxLevelCheck.h"
#include "SandboxShowcase.h"
#include "SandboxSky.h"
#include "ScreenHost.h"
#include "StreamingCellsView.h"
#include "TextureStreamingCaptureOptions.h"

#include <Base/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringView.h>
#include <Input/InputTypes.h>
#include <Launch/Application.h>

namespace rocks {

class HostSettings;
class ModuleLoader;

} // namespace rocks

namespace sandbox {

// 시험용 패드 주입 하나다(`--inject-pad-after-hud-ready N:<button>` — Docs/Design/UiToolkit/
// 51-Ut5Completion/51.10-Ug6Design.ko.md UG6a 3항): HUD 표시줄 준비 프레임 R 뒤 R+frame번째
// PumpEvents에 패드 0의 button을 누른 snapshot, 다음 PumpEvents에 놓은 snapshot을 넣는다.
struct EnginePadInjection {
    rocks::uint64 frame = 0;
    rocks::input::GamepadButton button = rocks::input::GamepadButton::South;
};

// `--inject-pad-after-hud-ready`를 받는 횟수다.
inline constexpr rocks::usize MaxEnginePadInjections = 16;

// 장면이 준비된 뒤 바꿀 설정 하나다(`--set-after-scene-ready N:<이름>=<값>`). 글자는 명령줄을
// 가리킨다.
struct EngineSettingStep {
    rocks::uint64 frame = 0;
    rocks::StringView name;
    rocks::StringView value;
};

// `--set-after-scene-ready`를 받는 횟수다.
inline constexpr rocks::usize MaxEngineSettingSteps = 8;

// 실행 이름이다(모듈 이름 — Game 타깃 `Sandbox`, 소스 모드 Program 타깃 `SandboxSource`).
// 충돌 보고 프로그램 이름·로그 호스트 이름·시작 단계 보정 대상 이름이 이것이라 두 실행의 값이
// 섞이지 않는다(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 3).
inline constexpr const char* SandboxProgramName = ROCKS_MODULE_NAME_TEXT;

// 엔진 호스트 설정이다(Sandbox --engine [--window]).
struct EngineHostOptions {
    // 실행할 프레임 수다(EngineConfig::maxFrames). 0이면 상한이 없다(창 모드 기본 — 창을 닫거나
    // Ctrl-C로 끝낸다).
    rocks::uint64 frames = 60;
    // 창을 열고 키보드·마우스·게임패드 입력을 첫 LocalPlayer로 넘긴다(Docs/Design/EngineRuntime
    // 21.5절). 실제 시간 delta로 돈다.
    bool window = false;
    // 창의 client 영역 크기(픽셀)다(`--window-size <W>x<H>`).
    rocks::uint32 windowWidth = 1280;
    rocks::uint32 windowHeight = 720;
    // 카메라 앞에 자기 재질 슬롯으로 표시할 쿠킹된 정적 메시다.
    rocks::Guid previewMesh{};
    rocks::Transform previewPlacement{rocks::Quatd::Identity(), {400, 0, 0}, rocks::Vec3d::One()};
    // 시험용: 창·게임패드 입력을 pawn에 넘기지 않는다(`--ignore-input` — capture 시험이 사람
    // 입력에 흔들리지 않게).
    bool ignoreInput = false;
    // 시험용: 게임 스레드에 온 입력 이벤트를 하나씩 로그로 남긴다(`--log-input` —
    // Docs/Design/TouchInput.ko.md 4.2절 검증).
    bool logInput = false;
    // 게임 HUD를 capture 실행에서도 띄우고, 띄우지 못하면 실행 실패다(`--hud` — Docs/Design/
    // UiToolkit 51.5절 "Sandbox HUD"). 없으면 창 렌더 실행은 HUD가 쿠킹에 있을 때 띄우고
    // capture 실행은 띄우지 않는다.
    bool hud = false;
    // HUD를 띄운 뒤 첫 프레임 전에 inventory 견본(W_Inventory)을 연다(`--inventory` — Docs/Design/
    // UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 UH3e4). 글꼴이나 쿠킹의 견본이
    // 없어 열지 못하면 실행 실패다. hud가 참이어야 한다.
    bool inventory = false;
    // HUD를 띄운 뒤 대화 견본을 연다(`--conversation=dialogue|chat|subtitles` — Docs/Design/
    // UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 18항). 첫 프레임 전에 열고,
    // captureAfterHudReady가 있으면 HUD 표시줄이 준비된 프레임에 연다(패드 주입과 기준 프레임이
    // 같다). 글꼴이나 쿠킹의 견본이 없으면 실행 실패다. hud가 참이어야 한다.
    SandboxConversationKind conversation = SandboxConversationKind::None;
    // 기본 맵에 월드 패널 견본을 놓고 커서를 보인다(`--world-panel` — Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.11-Uh6Design.ko.md 53.11.7절 UH6e4). captureAfterHudReady의 준비는 패널이
    // 장면에 보일 때까지 기다린다. hud가 참이어야 한다.
    bool worldPanel = false;
    // 시험용: 준비 프레임 뒤에 마우스로 패널의 단추를 한 번 누른다(`--press-world-panel`).
    // worldPanel과 captureAfterHudReady가 있어야 한다.
    bool pressWorldPanel = false;
    // 기본 맵 대신 채울 쇼케이스다(`--showcase <name>` — Docs/Design/MaterialSystem 20장, 지형
    // 장면은 Docs/Design/Terrain 14.7.4절과 14.7.5절).
    SandboxShowcase showcase = SandboxShowcase::None;
    // 기본 맵 대신 여는 레벨 패키지의 논리 경로다(`--level=<경로>[?옵션]` — Docs/Design/Terrain
    // 9.7.7절). LevelPackageMap으로 열므로 다른 게임이 레벨을 여는 길과 같다. 콘텐츠는
    // `asset.cooked_root`의 쿠킹이나 `--editor-source`에서 읽고, 둘 다 없으면 Main이 TestContent
    // 쿠킹을 찾는다. 비면 기본 맵이다. 레벨을 열지
    // 못하면 엔진 시작이 실패한다(종료 1).
    rocks::StringView levelPath{};
    // 그 맵 옵션이다("?key=value" 이어붙임, 없으면 빈다).
    rocks::StringView levelOptions{};
    // 레벨에서 이 태그를 가진 Actor를 첫 플레이어의 시점으로 삼는다(`--view-tag=<태그>`). 여럿이면
    // 먼저 만든 것이다. 비면 플레이어 Pawn이 보는 대로다. 없으면 실행 실패다(종료 1).
    rocks::StringView viewTag{};
    // 열린 레벨에 돌릴 레벨 검사다(`--level-check=<이름>` — Docs/Design/Plume/10-Renderers/
    // 10.20-Pu6eSandboxScene.ko.md 10.20.4절). levelPath·창 렌더 경로·capturePath·frames·
    // fixedFrameDelta가 있어야 하고 다른 캡처 프레임 인자와 같이 쓰지 않는다(Main이 확인한다).
    // 검사가 단계마다 카메라·활성을 바꾸고 화면을 남겨 판정한다. 판정이 실패하거나 단계를 다 돌지
    // 못하면 종료 1이다.
    SandboxLevelCheck levelCheck = SandboxLevelCheck::None;
    // 쇼케이스 자동 투어로 시작한다(`--showcase-tour` — Docs/Design/MaterialSystem 20.12절).
    bool showcaseTour = false;
    // 투어를 시작하는 시각(초)이다(`--showcase-tour-start <seconds>` — 뒤쪽 장면 확인용).
    rocks::uint64 showcaseTourStart = 0;
    // 공중 항모 데모의 투어가 시작 단추를 기다린다(`--showcase-wait-start`).
    bool showcaseWaitStart = false;
    // 공중 항모 데모의 그래픽스 옵션창을 이 탭(1–10)으로 연 채 시작한다(`--graphics-menu <1-10>` —
    // capture에도 보인다). 0이면 닫힌 채다.
    rocks::uint32 graphicsMenu = 0;
    // 그래픽스 옵션의 값을 하나씩 적용해 보고 끝낸다(`--graphics-options-check` —
    // SkyCarrierGraphicsCheck). 하나라도 적용되지 않으면 실행 실패다.
    bool graphicsOptionsCheck = false;
    // 시작할 때 고를 그래픽스 옵션이다(`--graphics-choice "<옵션>=<값>"` — 옵션창에 보이는 이름,
    // 여러 번 줄 수 있다). 없는 이름이면 실행 실패다. 문자열은 명령줄 인자 수명이다.
    static constexpr rocks::usize MaxGraphicsChoices = 8;
    const char* graphicsChoices[MaxGraphicsChoices] = {};
    rocks::usize graphicsChoiceCount = 0;
    // 장면 대신 Radia가 보는 것을 그린다(`--radia-view <1-13>` — RenderData ViewDesc.h
    // RadiaVisualization의 값, 예: 3 = surface cache의 빛, 9 = 직접광). 0이면 장면이다.
    rocks::uint32 radiaView = 0;
    // 이 전시물(머티리얼 이름 — 예 MI_WaterClear) 앞에서 시작한다(`--showcase-focus <name>` —
    // Docs/Design/MaterialSystem 20.23절). null이면 전경 시작점이다. 문자열은 명령줄 인자 수명이다.
    const char* showcaseFocus = nullptr;
    // 시험용: 그 전시물의 구체를 런타임 머티리얼로 바꿔 초록으로 칠한다(`--showcase-focus-recolor`
    // — Docs/Design/Terrain 14.4.2절 TNR1c2). 파라미터 BaseColor가 있는 전시물만 색이 바뀐다.
    bool showcaseRecolor = false;
    // 하늘 구성이다(`--sky hdri|atmosphere` — Docs/Design/Renderer 28.10.2절).
    SandboxSky sky = SandboxSky::Atmosphere;
    // 시험용: 창 모드도 실제 시간 대신 고정 프레임 시간(1/60초)으로 돈다(`--fixed-frame-delta` —
    // 자동 노출·Time 머티리얼이 프레임 수로만 정해져 capture가 기계 속도에 흔들리지 않게). 게임
    // HUD의 UI 시계도 같은 시간으로 흐른다.
    bool fixedFrameDelta = false;
    // 고정 프레임 시간의 초당 장수다(`--fixed-frame-rate <N>`). 느린 기계에서 보이는 결함을 그
    // 속도로 되풀이해 볼 때 낮춘다.
    rocks::uint32 fixedFrameRate = 60;
    // Engine branch 설정 파일(JSON)이다. 엔진 층 파일 다음 Project 층으로 읽는다(log.*는 "Settings"
    // 섹션). null이면 읽지 않는다.
    const char* configPath = nullptr;
    // trace 파일 경로다(`--trace-file <path>`, trace.file 명령과 같다). null이면 열지 않는다.
    const char* traceFile = nullptr;
    // 명령줄 `--set=<target>=<value>`·`--trace=<목록>`·`--culture=<태그>`·`--format-culture=<태그>`
    // 인자다(나온 순서). 실행 동안 빌린다.
    rocks::Span<const rocks::StringView> arguments{};
    // 시험용: 0이 아니면 이 번째 PumpEvents에서 launch::RequestTermination()을 부른다(Ctrl-C
    // 처리기가 남기는 것과 같은 표시). 종료 요청 다리가 그 표시를 보고 정상 종료로 잇는지 확인한다.
    rocks::uint64 requestTerminationAtFrame = 0;
    // 시험용: 0이 아닌 값마다 그 번째 PumpEvents에서 입력 큐에 KeyDown(W)를, 다음 PumpEvents에서
    // KeyUp(W)를 넣는다(창 펌프와 같은 자리 — `--inject-key-at-frame N`은 두 번까지).
    rocks::uint64 injectKeyAtFrames[2] = {};
    // 시험용: 0이 아니면 게임 HUD를 띄운 뒤 첫 플레이어를 UiOnly로 두고 이 번째 PumpEvents에서
    // GameOnly로 돌린다(`--hud-ui-only-until-frame N` — Docs/Design/UiToolkit 51.6절 "UG2b 세부").
    // --hud가 있어야 한다.
    rocks::uint64 hudUiOnlyUntilFrame = 0;
    // 시험용: 화면이 월드를 그리지 않고 HUD만 검정 바탕에 그린다(`--hud-only` — Docs/Design/
    // UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6b 2항). --hud가 있어야 한다.
    bool hudOnly = false;
    // 시험용: 0이 아니면 이 번째 PumpEvents에서 창 client 크기를 시험 크기(1000×600)로 바꾼다
    // (`--resize-at-frame N` — Docs/Design/Renderer 29.8절 RS6c resize 뒤 대조).
    rocks::uint64 resizeAtFrame = 0;
    // 시험용: 장면이 준비된 프레임 R에서 이만큼 지난 프레임에 창 크기를 위와 같이 바꾼다
    // (`--resize-after-scene-ready N` — Docs/Design/Renderer 57.7절). 0이면 쓰지 않는다. 2 이상이고
    // captureAfterSceneReady가 있어야 한다(Main이 확인한다).
    rocks::uint64 resizeAfterSceneReady = 0;
    // 시험용: R에서 frame만큼 지난 프레임의 처음에 설정을 바꾼다(`--set-after-scene-ready
    // N:<이름>=<값>` — Docs/Design/Renderer 57.7절). 같은 조건이다.
    EngineSettingStep settingSteps[MaxEngineSettingSteps];
    rocks::usize settingStepCount = 0;
    // 시험용: 기본 맵의 정육면체 꼭짓점에 디버그 글자를 띄운다(`--debug-text` — Docs/Design/
    // EngineRuntime 45.10절). 글자는 게임 HUD가 있어야 보인다.
    bool debugText = false;
    // 시험용: 기본 맵의 화면에 글자와 도형을 바로 그린다(`--screen-canvas` — ScreenCanvasSample.h).
    bool screenCanvas = false;
    // 시험용 장면 카메라 경로다(`--camera-path` — Docs/Design/Renderer 29.9절 RS6d3).
    screen::ScreenCameraPath cameraPath = screen::ScreenCameraPath::None;
    // 창 모드의 렌더 경로다(Docs/Design/RenderBase 18.5절 1항, `--graphics=`·`--no-render`).
    bool render = true;
    screen::ScreenBackend graphics = screen::ScreenBackend::Auto;
    // API 검증 계층이다(`--graphics-validation`, `--gpu-validation`).
    screen::ScreenValidation graphicsValidation = screen::ScreenValidation::Off;
    // 창 모드의 시작 화면(스플래시)을 띄우지 않는다(`--no-splash`, Docs/Design/SplashScreen 4절).
    bool noSplash = false;
    // 창을 화면에 띄우지 않는다(`--hidden-window` — 그리기·capture는 그대로 돌고 시작 화면도 없다).
    // 자체 검사의 자식 실행이 쓴다.
    bool hiddenWindow = false;
    // 화면 capture PNG 경로다(`--capture <path>`, Docs/Design/Renderer 23.7절 RS0b4e — 창 렌더
    // 경로와 frames가 있어야 한다). 상태 패널은 끄고, captureFrame 번째 프레임부터 매 프레임
    // capture해 실행 뒤 마지막 것을 RGBA8 PNG로 쓴다(쓰지 못하면 실행 실패).
    const char* capturePath = nullptr;
    // 생성 프레임의 PNG 경로다(`--capture-generated <path>`, Docs/Design/Renderer 57.7절).
    // capturePath와 함께 쓰고, 담는 프레임도 같다. 생성한 프레임이 하나도 없으면 실행 실패다.
    const char* captureGeneratedPath = nullptr;
    // 엔진의 최종 소리를 captureAudioSeconds초 녹음할 float WAV 경로다(`--capture-audio <wav>
    // --capture-audio-seconds N` — AudioEngineSubsystem::StartOutputCapture). 오디오 장치가
    // 준비되면 시작하고 파일을 쓴 뒤 엔진을 끝낸다. 시작하지 못했거나 그 전에 끝나면 실행 실패다.
    const char* captureAudioPath = nullptr;
    // captureFrame 번째 프레임(기본 1)부터 마지막 프레임까지 창 화면을 이어 쓸 파일의
    // 경로다(`--capture-video <path>`). 머리말 없는 RGBA8(위 행부터)이라 1080p 1초가 약 0.5 GB이고
    // 인코더가 창 크기를 따로 받는다. fixedFrameDelta와 함께 쓰므로 그리는 속도와 상관없이 초당
    // 60장이다.
    const char* captureVideoPath = nullptr;
    // 테두리 없이 화면 전체를 쓴다(`--fullscreen`).
    bool fullscreen = false;
    rocks::uint64 captureAudioSeconds = 0;
    // 0이면 frames − 1번째 프레임이다(`--capture-frame N`).
    rocks::uint64 captureFrame = 0;
    // 0이 아니면 쇼케이스 머티리얼 셰이더 공급이 가라앉은 프레임 S의 이 수만큼 뒤(S + K)에
    // capture하고 S + K + 1에서 끝낸다(`--capture-after-supply K` — Docs/Design/MaterialSystem
    // 11.6절 MDS-4). 소스 모드(editorSourceProject)·쇼케이스·capturePath·창·frames가 있어야
    // 하고 captureFrame과 같이 쓰지 않는다(Main이 확인한다). frames는 상한이다 — 그 전에 끝나거나
    // 판정할 수 없거나(장면 연결·머티리얼 없음) 실패한 머티리얼이 있으면 실행 실패(1)다.
    rocks::uint64 captureAfterSupply = 0;
    // 0이 아니면 HUD 동작 표시줄이 준비된 프레임 R의 이 수만큼 뒤(R + K)에 capture하고 R + K +
    // 1에서 끝낸다(`--capture-after-hud-ready K` — Docs/Design/UiToolkit/51-Ut5Completion/
    // 51.07-Ug3Design.ko.md UG3c4c). hud·capturePath·frames가 있어야 하고 captureFrame·
    // captureAfterSupply와 같이 쓰지 않는다(Main이 확인한다). frames는 상한이다 — 그 전에 준비되지
    // 않거나 capture 전에 끝나면 실행 실패(1)다.
    rocks::uint64 captureAfterHudReady = 0;
    // 0이 아니면 레벨의 지형이 다 그려진 프레임 R의 이 수만큼 뒤(R + K)에 capture하고 R + K + 1에서
    // 끝낸다(`--capture-after-terrain-ready K` — Docs/Design/Terrain 9.7.7절). 다 그려졌다는 것은
    // 컴포넌트가 기다리는 에셋이 없고, 그 뒤에 넘긴 프레임에서 렌더러가 머티리얼을 기다리지 않고
    // 화면에 보이는 지형을 그렸다는 뜻이다. levelPath·capturePath·창·frames가 있어야 하고 다른
    // 캡처 프레임 인자와 같이 쓰지 않는다(Main이 확인한다). frames는 상한이다. 그 전에 다 그려지지
    // 않거나 capture 전에 끝나면 실행 실패(1)다.
    rocks::uint64 captureAfterTerrainReady = 0;
    // 0이 아니면 장면 내용이 처음 다 준비된 프레임 R의 이 수만큼 뒤(R + K)에 capture하고 R + K +
    // 1에서 끝낸다(`--capture-after-scene-ready K` — Docs/Design/Renderer 29.9절). 준비될 때까지
    // World를 멈추고, 카메라 경로와 view의 프레임 번호를 R부터 세므로 읽는 데 걸린 시간이 화면을
    // 바꾸지 않는다. capturePath·창·frames가 있어야 하고 다른 캡처 프레임과 같이 쓰지 않는다(Main이
    // 확인한다). frames는 상한이다 — 그 전에 준비되지 않거나 capture 전에 끝나면 실행 실패(1)다.
    rocks::uint64 captureAfterSceneReady = 0;
    // None이 아니면 장면이 준비된 뒤 스트리밍 셀을 내리거나 내렸다가 다시 올리고, 그때부터 K 프레임
    // 뒤에 capture한다(`--streaming-cells unloaded|reloaded` — Docs/Design/Ignis 14.17.9절).
    // captureAfterSceneReady가 있어야 한다(Main이 확인한다). 셀을 내리거나 올리지 못하면 실행
    // 실패(1)다.
    StreamingCellsView streamingCells = StreamingCellsView::None;
    // 장면이 준비된 뒤 텍스처 스트리밍을 움직이고 보고를 쓰는 일이다(Docs/Design/TextureStreaming
    // 5.9.2·5.10.7절): `--texture-streaming-lower`, `--texture-streaming-sweep`,
    // `--texture-streaming-pin`, `--texture-streaming-report`. 일을 마친 뒤부터 K 프레임을 세어
    // 찍고, 찍은 프레임에 스트리밍이 가라앉아 있지 않으면 보고를 쓰는 실행은 실패(1)다.
    // captureAfterSceneReady가 있어야 하고 streamingCells와 같이 쓰지 않는다. 앞의 셋은 많아야
    // 하나이고, 왕복은 cameraPath와 같이 쓰지 않는다(Main이 확인한다).
    TextureStreamingCaptureOptions textureStreaming;
    // 볼륨 라이트맵의 표본을 구로 보인다(`--volume-lightmap-samples` —
    // Docs/Design/Ignis 14.17.7절). 볼륨은 장면이 준비된 뒤에도 올라올 수 있으므로,
    // captureAfterSceneReady와 함께 쓰면 장면이 기다리는 것이 없을 때부터 K를 센다.
    bool volumeLightmapSamples = false;
    // 시험용 패드 주입이다(앞 padInjectionCount개 — frame이 2 이상씩 오른다. captureAfterHudReady가
    // 있어야 한다 — Main이 확인한다).
    EnginePadInjection padInjections[MaxEnginePadInjections] = {};
    rocks::usize padInjectionCount = 0;
    // Sparks 리터럴 사전 경로다(`--export-sparks-dictionary <path>`, Docs/Design/ScriptRuntime/
    // 24-EI5h.ko.md 28.6절 h2-D4). null이 아니면 엔진을 시작해 첫 프레임 전에 사전(엔진 태그 사전·
    // GameInstance 액션 이름 사전·호스트 설정 문맥)을 쓰고 엔진을 끝낸다(종료 코드 0, 실패 1).
    // Release에는 내보내기 모듈(Developer)이 없어 실패다.
    const char* exportSparksDictionaryPath = nullptr;
    // 에디터 에셋 소스 모드의 프로젝트 디렉터리다(`--editor-source=<dir>` —
    // Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 3, SandboxSource 타깃
    // 비출시 빌드만). null이 아니면 Engine 전에 프로젝트 세션과 소스 호스트를 열고 EngineAssets가
    // 소스에서 읽는다(쿠킹 루트를 쓰지 않는다). 시작 실패는 종료 1이다. 문자열은 명령줄 인자
    // 수명이다.
    const char* editorSourceProject = nullptr;
};

// 헤드리스 엔진 실행이다(Docs/Design/LoggingSystem.ko.md 5.1절 — tick이 있는 엔진 호스트는 Async,
// Docs/Design/ConfigSystem.ko.md 5.3절 — 부트 순서). 설정 문맥은 이 호스트가 하나만 만들고 엔진이
// 빌려 쓴다. 순서:
//   1) 모듈 타입·설정 등록(log.*, trace.*·TracePresets) → 2) 엔진 층 파일(LoadConfigFiles —
//   실행 파일 위쪽에서 찾은 Engine 폴더) → 3) --config 파일(Project 층) → 4) --set(Session 층) →
//   Sync → 5) CompleteStartup → 6) LogHost 설치(기본 Async·stderr) → 7) trace 세션·콘솔 명령·
//   --trace → 8) 호스트 단계 모듈(PostConfigInit — Launch의 모듈 로더 context.Modules()) → 엔진
//   루프(프레임마다 sync 지점) → 엔진 정리(엔진 묶음 모듈 종료) → 호스트 묶음 모듈 종료 → trace
//   정지 → 설치 해제 → LogHost::Stop → 설정 문맥 파괴. LogHost가 멈춘 출력 스레드를
//   포기했으면(WriterAbandoned) LogHost와 설정 문맥을 파괴하지 않고
//   context.RequestExitWithoutStaticTeardown()으로 Launch가 정리(크래시 수집 해제) 뒤 정적 소멸
//   없이(ExitProcessWithoutTeardown) 끝내게 한다. allocator는 context.DefaultAllocator()다.
// 설치 전 설정 오류는 비상 경로(stderr)로만 나간다. 성공 0, 실패 1, 설정 오류 2다.
int RunEngineHost(rocks::launch::ApplicationContext& context,
                  const EngineHostOptions& options) noexcept;

// 엔진 층 파일, configPath, `--set`까지 읽어 settings의 시작을 끝낸다(RunEngineHost 1–5단계). 엔진
// 없이 World를 여는 실행도 이것으로 게임과 같은 설정을 읽는다. engineDirectory는 엔진 폴더 경로를
// 받을 칸이고 찾지 못하면 빈다(Warning을 남기고 코드 기본값으로 돈다).
//
// 성공 0, 문맥을 만들지 못하면 1, 설정 파일이나 인자를 쓸 수 없으면 2다. 까닭은 HostSettings가
// 기록했다.
//
// 사용 예:
//   HostSettings settings(allocator);
//   char engineDirectory[SandboxEngineDirectoryBytes] = {};
//   if (const int failed = StartSandboxSettings(settings, context.Modules(), options,
//                                               engineDirectory); failed != 0) {
//       return failed;
//   }
int StartSandboxSettings(rocks::HostSettings& settings, rocks::ModuleLoader& modules,
                         const EngineHostOptions& options,
                         rocks::Span<char> engineDirectory) noexcept;

// StartSandboxSettings에 넘길 엔진 폴더 경로 칸의 크기다.
inline constexpr rocks::usize SandboxEngineDirectoryBytes = 4096;

// --self-test의 한 단계다. 이 실행 파일을 `--engine --frames 3`으로 다시 띄워 종료 코드 0과
// stderr의 엔진 시작·Run 종료·종료 줄을 확인하고, 설정 파일(Sync·파일 기록)로 다시 띄워 로그 파일에
// 종료 줄이 남는지 확인한다(창·GPU가 필요 없다). 실패 수를 돌려준다.
rocks::uint32 RunEngineHostSelfTest() noexcept;

// 머티리얼 쇼케이스 화면 시험만 돈다(`--showcase-self-test` — Docs/Design/MaterialSystem 20.6절과
// HDRI 하늘 기본 맵 Renderer 28.10.2절, RunEngineHostSelfTest에도 들어 있다). 통과 0, 실패 1,
// TestContent 쿠킹이 없어 돌지 않았으면 NOT RUN을 찍고 2다.
rocks::uint32 RunMaterialShowcaseSelfTest() noexcept;

// 게임 HUD 화면 시험만 돈다(`--hud-self-test` — Docs/Design/UiToolkit 51.5절 "Sandbox HUD"·51.6절
// HUD 입력 모드·51.7절 UG3c4c 동작 표시줄, RunEngineHostSelfTest에도 들어 있다). 통과 0, 실패 1,
// TestContent 쿠킹이 없어 돌지 않았으면 NOT RUN을 찍고 2다.
rocks::uint32 RunGameHudSelfTest() noexcept;

} // namespace sandbox
