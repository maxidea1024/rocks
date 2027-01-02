#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Statistics/UiStatisticsPublisher.h>
#include <UiWorld/GameViewportHost.h>
#include <UiWorld/InputRoute.h>
#include <UiWorld/ViewportInputState.h>
#include <UiWorld/ViewportWorldInput.h>

namespace rocks::ui {

class DebugTextLayer;
class LaneUiRenderer;
class ScreenInputRouter;
class VirtualJoystickElement;

} // namespace rocks::ui

namespace rocks {

class GameViewportUiSubsystem;

// 게임 창 하나의 UI다(UE UGameViewportClient의 viewport overlay·플레이어 layer·입력 상태와
// FSceneViewport의 capture — Docs/Design/UiToolkit 51.5절). 호스트가 게임 창마다 하나 만들어
// GameViewportUiSubsystem에 건다.
//
// 구조: 자기 Application(창 하나)의 root Overlay에 아래에서부터 플레이어 layer 묶음과 전체 화면
// canvas를 쌓는다(UE 전체 화면 canvas는 ZOrder + 10). 분할 화면이 없는 지금 플레이어 영역은 모두
// 창 전체다. 맨 위에는 게임 UI를 숨겨도 보이는 덮는 canvas가 있다(OverlayLayer — 콘솔 같은 도구).
//
// 그리기: 게임 lane에서 Record가 창 대상 그리기 목록을 draw buffer에 더하고 호스트가
// RecordWindows로 넘긴다(Sandbox ScreenOverlay와 같은 경로). 창 안 영역에 놓인 viewport(Strata
// Tryout — UE Selected Viewport)는 RecordToTexture로 텍스처에 그리고 호스트가 장면 위에
// 합성한다. 크기·입력 좌표·LockPointer 좌표는 모두 viewport 지역 값이고 창 좌표로는 호스트가
// 바꾼다.
//
// 입력: RouteInput이 플레이어의 입력 사건 하나를 UI와 게임 중 어디로 보낼지 정한다. 판정 순서는
// 입력 무시 → capture 중 마우스 → UI 먼저다(손가락은 capture 중에도 UI를 먼저 거친다). capture는 UE
// FSceneViewport처럼 누름·놓음·창 focus 상실·되찾음의 상태 기계이고, 창 기능(커서·가둠·상대 이동)은
// GameViewportHost로 부른다. 덮는 입력 층(BeginOverlayInput)이 열려 있으면 이 모든 판정보다 먼저
// 그 층이 사건을 받는다.
//
// 사용 예(호스트, 게임 lane):
//   GameViewportUi viewport(allocator, windowHost);
//   REQUIRE(viewport.Create());
//   (void)viewport.Resize(width, height, scale);
//   REQUIRE(viewport.AttachRenderer(uiRenderer));       // 보관 표면·그림자·post buffer 타깃
//   (void)subsystem.Attach(viewport);
//   viewport.BeginFrame();
//   auto route = viewport.RouteInput(player, event);   // ToGame이면 게임 입력에 넣는다
//   (void)viewport.Record(window, *buffer);
//
// 수명: host와 allocator는 이 객체보다 오래 산다. 붙은 Widget의 ObjectRegistry도 이 객체보다
// 오래 살아야 한다(미룬 해체 대기열이 UserWidget을 붙잡는다). 지우기 전에 Subsystem에서 Detach한다.
// 붙은 채 지우면 Error를 남기고 스스로 Detach한다(그 Subsystem이 살아 있어야 한다).
// 스레드: 게임 lane 전용이다.
class ROCKS_UIWORLD_API GameViewportUi final {
public:
    // 전체 화면 canvas의 Overlay z 순서다(UE GameViewportSubsystem.cpp 192행 ZOrder + 10).
    static constexpr int32 FullScreenZOrder = 10;
    // 덮는 canvas의 Overlay z 순서다. 전체 화면 canvas보다 위다.
    static constexpr int32 OverlayLayerZOrder = 20;

    GameViewportUi(Allocator& allocator, GameViewportHost& host,
                   const ViewportInputState& initial = {}) noexcept;
    // 붙어 있으면 Error와 함께 Detach한 뒤 root를 떼고 Application을 닫는다(미룬 해체 통지를
    // 돌린다 — UiToolkit 21.4절).
    ~GameViewportUi() noexcept;
    GameViewportUi(const GameViewportUi&) = delete;
    GameViewportUi& operator=(const GameViewportUi&) = delete;

    // root Overlay·플레이어 layer 묶음·전체 화면 canvas를 만든다. 두 번 부르면 Busy, 할당 실패는
    // 그 오류다.
    Result<void> Create() noexcept;

    // 창 client 크기(픽셀)와 UI 배율이다. UI 좌표 = 픽셀 / 배율. 0 크기, 유한하지 않거나 0 이하
    // 배율은 InvalidArgument다.
    Result<void> Resize(uint32 width, uint32 height, float scale) noexcept;
    // UI 좌표로 본 크기(픽셀 / 배율)다. Resize 전이면 0이다. 배치 전에 화면 너비가 필요할 때 쓴다.
    //
    // 사용 예:
    //   const float available = viewport.LogicalSize().x - margin;
    Vec2 LogicalSize() const noexcept;
    // 창이 전체 화면인지다(LockInFullscreen 판정).
    void SetFullscreen(bool fullscreen) noexcept;
    // 창(창 안 viewport면 그 패널)의 키보드 focus다. 첫 값은 focus 있음이다. 잃으면 capture를 푼다
    // (UE 영구 capture도 focus 상실에서 푼다). 되찾음은 입력 사건이 없으므로 호스트가 늘 이것으로
    // 알린다. 되찾을 때 captureAllowed이고 영구 capture 모드이며 입력 무시가 아니고 크기가
    // 정해졌으면 viewport 가운데를 기준으로 바로 capture한다(UE OnFocusReceived — SceneViewport.cpp
    // 1418–1440행). 게임 창(Sandbox)은 늘 켠다. Strata Tryout은 늘 끈다: UE 에디터의 마우스 원인
    // capture는 누름 경로가 먼저 걸므로, 포인터로 focus를 얻으면 이것을 부른 뒤 그 누름을
    // RouteInput에 보낸다(누른 자리에서 capture하고 첫 누름 소비를 지킨다 — 51.5절).
    //
    // 사용 예(Tryout 패널이 누름으로 focus를 얻음):
    //   viewport.SetWindowFocused(true, false);
    //   auto route = viewport.RouteInput(player, pressEvent);
    void SetWindowFocused(bool focused, bool captureAllowed) noexcept;

    // 플레이어 layer를 플레이어 묶음 끝에 더한다. 오류: 만들기 전 NotReady, null handle
    // InvalidArgument, 이미 있으면 AlreadyExists, 할당 실패.
    Result<SharedPtr<ui::AnchorCanvas>> AddPlayerLayer(ObjectHandle player) noexcept;
    // 플레이어 layer를 지운다. 위의 Widget을 먼저 떼야 한다(남았으면 Busy — 51.5절, layer 소멸은
    // Widget 통지 길이 아니다). 없으면 NotFound다. 그 플레이어의 UI focus·포인터 상태도 지운다.
    Result<void> RemovePlayerLayer(ObjectHandle player) noexcept;
    // 플레이어 layer다(없으면 null).
    SharedPtr<ui::AnchorCanvas> PlayerLayer(ObjectHandle player) const noexcept;
    // index번째로 더한 플레이어의 layer다(WorldWidgetComponent playerId 해석 — 없으면 null).
    SharedPtr<ui::AnchorCanvas> PlayerLayerAt(uint32 index) const noexcept;
    uint32 PlayerLayerCount() const noexcept;
    // index번째 플레이어의 월드 위젯 canvas다(화면 공간 WorldWidgetComponent —
    // Docs/Design/UiToolkit 53.11.4절 2항). 처음 부를 때 만들고, 모든 플레이어 layer보다 아래에
    // 둔다. 플레이어 layer를 지우면 함께 사라진다. 오류: 없는 플레이어 NotFound, 할당 실패.
    Result<SharedPtr<ui::AnchorCanvas>> EnsureWorldWidgetLayer(uint32 index) noexcept;
    // index번째 플레이어의 디버그 글자 Element다(ShowDebugTexts —
    // Docs/Design/EngineRuntime 45.3절). 처음 부를 때 만들고, 모든 월드 위젯 canvas보다 아래에
    // 둔다. 플레이어 layer를 지우면 함께 사라진다. 오류: 없는 플레이어 NotFound, 할당 실패.
    Result<SharedPtr<ui::DebugTextLayer>> EnsureDebugTextLayer(uint32 index) noexcept;
    // 이미 만든 디버그 글자 Element다(없으면 null).
    SharedPtr<ui::DebugTextLayer> DebugTextLayerAt(uint32 index) const noexcept;
    // index번째로 더한 플레이어다(없으면 빈 handle).
    ObjectHandle PlayerAt(uint32 index) const noexcept;
    // 플레이어의 화면에 바로 그린 것을 보일 Element를 정한다(ShowPlayerScreens —
    // Docs/Design/ScreenCanvas 3장). 앞의 것은 뗀다. null이면 비운다. 디버그 글자 위, 월드 위젯과
    // 터치 조작 아래에 화면 전체로 놓고 포인터를 주지 않는다. SetPlayerUiHidden이 함께 숨기고,
    // 플레이어 layer를 지우면 함께 떨어진다. 오류: 없는 플레이어 NotFound, 할당 실패(이때는
    // 비어 있다).
    Result<void> SetScreenDrawing(ObjectHandle player, SharedPtr<ui::Element> drawing) noexcept;
    // 지금 보이는 그 Element다(없으면 null).
    SharedPtr<ui::Element> ScreenDrawing(ObjectHandle player) const noexcept;
    // 플레이어의 화면 터치 조작 Element다(PlayerTouchControls — Docs/Design/TouchInput.ko.md
    // 5.3절). 처음 부를 때 만들고, 플레이어가 붙인 위젯보다 아래, 월드 위젯보다 위에 둔다. 플레이어
    // layer를 지우면 함께 사라진다. 오류: 없는 플레이어 NotFound, 할당 실패.
    Result<SharedPtr<ui::VirtualJoystickElement>> EnsureTouchControls(ObjectHandle player) noexcept;
    // 이미 만든 터치 조작 Element다(없으면 null).
    SharedPtr<ui::VirtualJoystickElement> TouchControls(ObjectHandle player) const noexcept;
    // 터치 조작 Element를 뗀다(잡고 있던 손가락은 취소된다). 없으면 아무 일도 없다.
    void RemoveTouchControls(ObjectHandle player) noexcept;
    // 메뉴가 그 플레이어의 게임 입력을 막는지다: viewport가 입력을 무시하거나, 활성 화면이 Menu
    // 모드나 modal이다. 터치 조작 값을 게임에 보낼지 정할 때 쓴다(TD30).
    bool BlocksGameInput(ObjectHandle player) const noexcept;
    // 화면 UI가 받지 않은 입력을 받을 월드 위젯 창구다(53.11.6절 — WorldWidgetSubsystem::
    // AttachViewport가 건다). null은 해제다. 오류: 이미 다른 창구가 있으면 Busy.
    Result<void> SetWorldInput(ViewportWorldInput* input) noexcept;
    // UI 1 단위의 픽셀 수다(Resize).
    float Scale() const noexcept;
    // 플레이어의 UI 사용자 번호(Application user)다. 없으면 NotFound다.
    Result<uint32> PlayerUser(ObjectHandle player) const noexcept;
    // 모든 플레이어 layer 위의 전체 화면 canvas다(만들기 전 null).
    const SharedPtr<ui::AnchorCanvas>& FullScreenLayer() const noexcept;
    // 게임 UI 모두보다 위의 canvas다(만들기 전 null). SetPlayerUiHidden이 숨기지 않는다. 게임 UI가
    // 아니라 게임을 덮는 도구(콘솔)를 붙인다.
    const SharedPtr<ui::AnchorCanvas>& OverlayLayer() const noexcept;

    // layer가 이 viewport의 입력을 모두 받게 한다(Docs/Design/GameConsole.ko.md 4.2절). 게임, 화면
    // 라우터, 월드 위젯, 플레이어의 UI는 EndOverlayInput까지 입력을 받지 않는다. 게임은 멈추지
    // 않는다.
    // - layer는 OverlayLayer() 아래에 있고 viewport 전체를 덮으며 포인터를 받는 요소여야 한다(덮지
    //   않은 자리의 누름은 아래 UI로 간다). focus는 layer 자신이나 그 자손이고 키보드 focus를
    //   받는다.
    // - 층은 플레이어와 다른 UI 사용자로 입력을 받는다. 열린 동안 게임이 SetInputState나 플레이어의
    //   focus를 바꾸면 값만 남고 닫은 뒤에 적용된다.
    // - 포커스가 layer와 layer가 연 팝업을 벗어나면 focus로 되돌린다.
    // - 게임이 누르고 있던 키와 단추의 놓음은 GameInputFilter가 게임에 보낸다.
    // 두 요소는 약한 참조로 쥔다. 열린 채 사라지거나 viewport에서 떨어지면 다음 사건이나 프레임에
    // Warning을 남기고 스스로 닫는다.
    // 오류: 만들기 전 NotReady, 빈 값이거나 layer가 이 viewport 밖이거나 focus가 layer 밖이면
    // InvalidArgument, 이미 열려 있거나 UI focus 알림 안이면 Busy, focus를 주지 못하면 그 오류.
    // 오류면 닫힌 상태로 돌아간다. focus를 주지 못한 오류면 이미 닫은 팝업, 취소한 누름, 풀린
    // capture는 돌아오지 않는다.
    //
    // 사용 예(콘솔):
    //   (void)viewport.OverlayLayer()->TryAddSlot(console, fullArea);
    //   REQUIRE(viewport.BeginOverlayInput(console, inputBox));
    //   ... 입력은 모두 console로 간다 ...
    //   viewport.EndOverlayInput();
    Result<void> BeginOverlayInput(const SharedPtr<ui::Element>& layer,
                                   const SharedPtr<ui::Element>& focus) noexcept;
    // 덮는 입력을 끝낸다. 커서, 가둠, capture는 그때의 InputState대로 돌아간다(영구 capture는 창
    // focus를 되찾을 때처럼 가운데에서 건다). 층에서 누른 채인 키와 단추는 한 번 놓아야 게임에
    // 간다. 열자마자 닫아도 게임이 누르던 것은 놓인다(다음 사건이나 프레임에 GameInputFilter가
    // 보낸다). 열려 있지 않으면 아무것도 하지 않는다. UI focus 알림 안에서 부르면 다음 BeginFrame에
    // 끝낸다.
    void EndOverlayInput() noexcept;
    bool HasOverlayInput() const noexcept;
    // BeginOverlayInput이 성공한 뒤 처음 부르면 참이다. 게임에 놓음을 보낼 때를 GameInputFilter가
    // 안다. 미룬 끝내기와 사라진 층을 먼저 처리하므로, 바로 뒤의 HasOverlayInput은 다음 사건이 갈
    // 곳과 같다. 다른 호스트는 부르지 않는다.
    bool TakeOverlayInputBegan() noexcept;
    ui::Application& App() noexcept;
    // 마지막 프레임의 UI 통계다(Docs/Design/UiToolkit 53.10.4절).
    const ui::UiFrameStatistics& Statistics() const noexcept {
        return statistics_.Statistics();
    }

    // 이 화면의 보관 표면·내용 그림자·post buffer 타깃을 만들 렌더러를 붙인다(Docs/Design/UiToolkit
    // 53.10.8절). 붙이지 않으면(headless) 그 Element들은 텍스처를 받지 못해 그려지지 않는다.
    // vectorImages는 앱과 보관 표면 안의 SVG brush를 푼다(null이면 그리지 않는다). 둘 다
    // DetachRenderer나 이 객체가 사라질 때까지 산다. 오류: 이미 붙었으면 Busy, 할당 실패.
    //
    // 사용 예:
    //   (void)viewport.AttachRenderer(screenHost.UiRenderer());
    //   ... 프레임 ...
    //   viewport.DetachRenderer();   // 렌더러를 멈추기 전
    //
    // LaneUiRenderer를 붙이면 그 렌더러로 render target에도 그린다(UiTargetPasses.h). 다른
    // UiRenderer면 화면만 그린다.
    Result<void> AttachRenderer(ui::LaneUiRenderer& renderer,
                                ui::VectorImageResolver* vectorImages = nullptr) noexcept;
    Result<void> AttachRenderer(ui::UiRenderer& renderer,
                                ui::VectorImageResolver* vectorImages = nullptr) noexcept;
    // 타깃을 모두 돌려주고 렌더러를 뗀다. 붙지 않았으면 아무것도 하지 않는다. 마지막 Record의
    // 버퍼가 이 객체의 pass를 가리키므로 그 버퍼를 넘긴 뒤에 부른다.
    void DetachRenderer() noexcept;
    // 붙인 LaneUiRenderer다. 없거나 다른 UiRenderer면 null이다.
    ui::LaneUiRenderer* LaneRenderer() const noexcept {
        return laneRenderer_;
    }
    // 거리장으로 바뀐 글리프처럼 그리기 목록은 그대로인데 화면이 바뀌었다. 다음 기록에서 보관
    // 표면을 모두 다시 그린다. 렌더러가 없으면 아무것도 하지 않는다.
    void InvalidateSurfaces() noexcept;
    // 글리프·아이콘을 올려 오른 텍스처 내용 revision을 지난 것으로 친다(UI 밖 변경이 아니다).
    // beforeUpload는 올리기 전 UiRenderer::TextureContentRevision()이다.
    void AdvanceTextureContentSeen(uint64 beforeUpload) noexcept;

    // 프레임을 시작한다(미룬 해체 통지가 여기서 돈다 — 21.4절). 입력 라우팅 전에 부른다.
    void BeginFrame() noexcept;
    // 배치·그리기 목록을 갱신해 창 대상(window)을 buffer에 더한다. buffer는 다음 RecordWindows까지
    // 이 객체의 그리기 묶음을 가리킨다. 렌더러가 붙어 있으면 다시 그릴 보관 표면 pass를 먼저
    // 쌓는다. 오류: 만들기 전이거나 크기가 없으면 NotReady, 배치·그리기·버퍼 오류는 그 오류(이번에
    // 쌓은 pass는 버리고, 먼저 쌓여 있던 pass는 남긴다).
    Result<void> Record(ui::UiWindowSurfaceId window, ui::UiDrawBuffer& buffer) noexcept;
    // 창 안 영역에 놓인 viewport를 그린다. 배치·그리기 목록을 갱신해 target(Resize 크기, 투명
    // 바탕)에 그리는 보관 pass를 buffer에 쌓는다(WorldWidgetPresenter와 같은 길). 보관 pass는
    // 다음 대상 앞에 그려지므로 호스트는 이 텍스처를 쓰는 자기 창 대상(AddWindow)보다 먼저
    // 부른다. target은 호스트가 Resize 크기의 감마 혼합 타깃(UiTargetBlendSpace::Gamma)으로 만들어
    // 쥔다. 보관 표면 pass와 실패 처리는 Record와 같다. 오류: 만들기 전이거나 크기가 없으면
    // NotReady, 빈 target은 InvalidArgument, 배치·그리기·버퍼 오류는 그 오류.
    //
    // 사용 예(Strata viewport 패널 — 장면 그림 위에 합성):
    //   (void)viewport.Resize(panelWidth, panelHeight, scale);
    //   (void)viewport.RecordToTexture(gameUiTexture, *buffer);
    //   ... 패널 Element가 장면 이미지 위에 gameUiTexture를 그린다
    //   (void)buffer->AddWindow(editorWindow, width, height, clear, editorBatch);
    Result<void> RecordToTexture(ui::UiTextureId target, ui::UiDrawBuffer& buffer) noexcept;

    // player의 입력 사건 하나를 보낸다. 마우스·터치·키·문자·패드는 UI(InputAdapter)와 게임 중
    // 어디로 갈지 정하고, 창 사건(focus 상실·capture 상실·마우스 떠남·테두리 누름)은 UI에 알린 뒤
    // ToGame이다 (게임 입력 상태도 정리해야 한다). 오류: 없는 플레이어 NotFound, UI 라우팅 오류.
    //
    // 그 플레이어에 화면 라우터가 걸려 있으면(SetPlayerRouter) UI가 처리하지 않은 사건은 라우터의
    // RouteUnhandled가 본다(UE viewport InputKey → ProcessInput — Docs/Design/UiToolkit 51.6절 UG2a
    // 6항). 참이면(화면이 처리했거나 Menu·modal 차단) 게임에 주지 않는다(ToUi). capture 중 포인터도
    // 라우터가 차단을 정한다.
    // IME 기록 마커는 플레이어를 보지 않고 ProcessTextInput으로 처리한다(ToUi).
    // 덮는 입력 층이 열려 있으면 플레이어가 없어도(null 포함) 층이 받고 결과는 ToUi다. 창 사건만
    // ToGame이다.
    Result<InputRoute> RouteInput(ObjectHandle player, const input::InputEvent& event) noexcept;
    // IME 기록 마커(InputEventType::TextInputMethod)를 처리한다. 창이 모아 둔 조합·확정 기록 가운데
    // record번까지를 지금 글자를 받는 편집 칸에 적용한다. 기록은 이미 그 칸의 것이므로 플레이어,
    // 초점, 입력 모드와 상관없다(Docs/Design/UiToolkit 53.18절). 앱에 텍스트 입력 서비스가 없으면
    // 아무것도 하지 않는다. 확정을 받은 처리기가 플레이어를 지울 수 있다.
    //
    // 사용 예(GameInputFilter — 플레이어를 고르기 전):
    //   if (event.type == input::InputEventType::TextInputMethod) {
    //       viewport.ProcessTextInput(event.textInputRecord);
    //   }
    void ProcessTextInput(uint32 record) noexcept;
    // 패드 상태 사건 하나를 라우팅 결과와 상관없이 UI 패드 상태에 맞춘다(51.6절 개정 27). UI 패드
    // 상태는 패드 번호마다 앱 전체 하나라, UI가 받지 못한 상태(맞는 플레이어·layer 없음, 라우팅
    // 실패, 라우팅 중 플레이어 제거)를 맞추지 않으면 그동안 놓은 단추를 눌린 것으로 기억해 나중에
    // 그 패드를 쓰는 플레이어의 첫 누름을 놓친다. 이미 같은 상태면 아무것도 바꾸지 않으므로
    // 라우팅한 사건에 다시 불러도 된다. 누름 사건은 만들지 않는다. player가 아직 있으면 그 사용자의
    // navigation 설정으로, 없으면(null 포함) focus 없는 별도 사용자와 기본 설정으로 맞춘다 — 그때
    // 스틱 방향은 기본 설정 기준이라, 그 패드를 나중에 쓰는 플레이어 설정과 다르면 "민 채 넘어온
    // 스틱" 판정이 한 번 어긋날 수 있다. 패드 상태가 아닌 사건은 무시한다.
    //
    // 사용 예(GameInputFilter — 사건마다 라우팅 뒤):
    //   viewport.NoteGamepadState(target != nullptr ? target->handle : ObjectHandle{}, event);
    void NoteGamepadState(ObjectHandle player, const input::InputEvent& event) noexcept;
    // 창 사건(FocusLost·PointerCaptureLost·MouseLeave·NonClientPressed) 하나를 라우팅 결과와
    // 상관없이 viewport 상태(focus·capture)와 UI에 알린다(51.6절 개정 28·29). 라우팅이 닿지 못한
    // 경우(대상 플레이어·layer 없음, 라우팅 실패, 라우터 고르기 중 플레이어 제거, 거르기 실패로
    // 버린 프레임)에도 capture·hover·팝업이 남지 않게 한다. RouteInput의 창 사건 처리와 같고 두 번
    // 알려도 결과가 같으므로 라우팅한 사건에 다시 불러도 된다. player가 아직 있으면 그 사용자로,
    // null이면 첫 플레이어 layer의 사용자로, 지정한 플레이어가 없거나 layer가 하나도 없으면 focus
    // 없는 별도 사용자로 알린다(MouseLeave의 hover 지우기는 사용자별이다 — 51.6절 개정 31).
    // 창 사건이 아니면 아무것도 하지 않는다. 오류: UI 라우팅 오류(viewport 상태는 이미 바꿨다).
    //
    // 사용 예(GameInputFilter — 사건마다 라우팅 뒤):
    //   if (auto noted = viewport.NoteWindowEvent(targetHandle, event); !noted) { /* Warning */ }
    Result<void> NoteWindowEvent(ObjectHandle player, const input::InputEvent& event) noexcept;

    // 플레이어의 화면 라우터를 건다(PlayerScreenUi가 활성 라우터를 고를 때마다 부른다). null이면
    // 뗀다. router는 걸려 있는 동안 살아 있어야 한다. 없는 플레이어는 NotFound다.
    Result<void> SetPlayerRouter(ObjectHandle player, ui::ScreenInputRouter* router) noexcept;
    // 플레이어의 PC 있음과 PC 커서 표시(UE APlayerController::bShowMouseCursor)를 알린다.
    // viewport는 PC가 있는 첫 플레이어의 값을 쓴다(UE GetFirstLocalPlayerController — 51.6절 UG2a
    // 3항). 없는 플레이어는 NotFound다.
    Result<void> SetPlayerCursor(ObjectHandle player, bool hasController, bool showCursor) noexcept;
    // 플레이어의 layer, 월드 위젯 canvas, 화면에 바로 그린 것을 숨기거나 보인다(PlayerScreenUi가
    // PC의 IsGameUiHidden을 알린다). 전체 화면 canvas는 숨긴 플레이어가 하나라도 있으면 숨는다.
    // 숨긴 UI는 포인터가 지나가고 키보드 focus와 화면 라우터는 그대로다. 디버그 글자는 남는다. 없는
    // 플레이어는 NotFound다.
    Result<void> SetPlayerUiHidden(ObjectHandle player, bool isHidden) noexcept;
    // SetPlayerUiHidden으로 숨긴 플레이어면 참이다. 없는 플레이어는 거짓이다. 화면 터치 조작이
    // 함께 숨으려고 읽는다(PlayerTouchControls).
    bool IsPlayerUiHidden(ObjectHandle player) const noexcept;
    // viewport에 키보드 focus를 준다(GameViewportHost::FocusViewport — 실패하면 Warning).
    void FocusViewport() noexcept;
    // 마우스 커서가 창 안에 보이고 화면 UI가 그 자리를 가리지 않는지다
    // (PlayerSceneView::cursorOverWorld에 넣는다). 손가락의 자리는 보지 않는다. 누르고 끄느라
    // 커서를 숨긴 동안은 숨기기 직전 자리로 답한다(UE도 그 자리로 계속 판정한다).
    bool IsCursorOverWorld() const noexcept;
    // 커서를 viewport 가운데로 옮긴다(GameViewportHost::SetCursorPosition — 실패하면 Warning).
    void CenterCursor() noexcept;

    // 입력 상태를 바꾼다(마지막으로 쓴 쪽이 이긴다 — UE ApplyInputMode가 viewport 하나를 바꾼다).
    // releaseCapture이거나, 입력 무시를 켜거나 capture 모드가 없음이 되면 걸린 capture를 푼다(UE
    // UiOnly·GameAndUi의 ReleaseMouseCapture). 잠금·커서·상대 이동은 새 상태대로 한 번에 다시
    // 건다.
    void SetInputState(const ViewportInputState& state, bool releaseCapture = false) noexcept;
    const ViewportInputState& InputState() const noexcept;
    // 걸린 capture를 푼다(UE SlateOperations.ReleaseMouseCapture — UiOnly·GameAndUi 적용).
    void ReleaseCapture() noexcept;
    // 창 focus가 있으면 지금 상대 이동으로 capture한다(UE GameOnly·영구 capture 화면 설정의
    // UseHighPrecisionMouseMovement). 기준점은 마지막 포인터 위치이고, 아직 모르면 viewport
    // 가운데다. 입력 무시나 capture 없음 모드면 아무것도 하지 않는다.
    void CaptureNow() noexcept;
    bool IsCaptured() const noexcept;
    // 첫 플레이어가 커서를 보이지 않는지다(UE PlayerController가 있고 ShouldShowMouseCursor가
    // 거짓). PC가 아직 없으면 거짓이다.
    bool IsPlayerCursorHidden() const noexcept;
    // viewport가 키보드 focus를 가졌는지다(창 focus가 있고, 첫 플레이어의 focus가 화면 UI에도 월드
    // 위젯에도 없음 — UE FSceneViewport::HasFocus). 이때 키는 게임으로 간다.
    bool ViewportHasFocus() const noexcept;
    // 그 플레이어의 UI focus를 비운다(viewport focus — UE GameOnly SetUserFocus(viewport)). 없는
    // 플레이어는 NotFound다.
    Result<void> ClearUserFocus(ObjectHandle player) noexcept;

private:
    friend class GameViewportUiSubsystem;

    struct PlayerEntry {
        ObjectHandle player;
        SharedPtr<ui::AnchorCanvas> layer;
        // 화면 공간 월드 위젯의 canvas다(쓰기 전 null).
        SharedPtr<ui::AnchorCanvas> worldWidgets;
        // 디버그 글자다(쓰기 전 null).
        SharedPtr<ui::DebugTextLayer> debugTexts;
        // 화면에 바로 그린 것과 그 자리다(쓰기 전 null).
        SharedPtr<ui::Overlay> screenDrawing;
        SharedPtr<ui::Element> drawing;
        // 화면 터치 조작이다(쓰기 전 null).
        SharedPtr<ui::VirtualJoystickElement> touchControls;
        uint32 user = 0;
        // 그 플레이어의 활성 화면 라우터다(없으면 null — PlayerScreenUi가 건다).
        ui::ScreenInputRouter* router = nullptr;
        // PC가 있는지와 PC 커서 표시다(PlayerScreenUi::Sync가 알린다).
        bool hasController = false;
        bool showCursor = false;
        // layer, worldWidgets, screenDrawing을 숨겼다.
        bool isUiHidden = false;
    };

    // 숨긴 플레이어가 있는지를 전체 화면 canvas에 맞춘다.
    void SyncFullScreenVisibility() noexcept;
    // 덮는 입력 층이 열린 동안의 RouteEvent다.
    Result<InputRoute> RouteOverlay(ObjectHandle player, const input::InputEvent& event) noexcept;
    // 층의 사용자 focus가 층과 층이 연 팝업 밖이면 정한 요소로 되돌린다.
    void RestoreOverlayFocus() noexcept;
    // element가 층이나 층이 연 팝업 안인지다.
    bool IsOverlayElement(const SharedPtr<ui::Element>& element) const noexcept;
    // 층의 요소가 사라졌거나 끝내기를 미뤘으면 끝낸다.
    void CheckOverlay() noexcept;
    // 영구 capture 모드이고 걸 수 있으면 viewport 가운데에서 건다. 걸었으면 참이다.
    bool ResumePermanentCapture() noexcept;
    // 사건이 알려 준 커서 자리와 마지막 포인터 자리를 적는다.
    void TrackPointer(const input::InputEvent& event) noexcept;
    const PlayerEntry* FindPlayer(ObjectHandle player) const noexcept;
    PlayerEntry* FindPlayerForWrite(ObjectHandle player) noexcept;
    uint32 FreeUser() const noexcept;
    // PC가 있는 첫 플레이어다(UE GetFirstLocalPlayerController — 없으면 null).
    const PlayerEntry* FirstControllerPlayer() const noexcept;
    // capture 규칙이 보는 PC 커서 표시다(UE PC && ShouldShowMouseCursor — PC가 없으면 거짓).
    bool CaptureSeesCursor() const noexcept;
    // 커서가 보이는지다(UE GetCursor — 창 focus도 capture도 없으면 보임, PC가 없으면 보임).
    bool CursorShown() const noexcept;
    bool CaptureStartsOn(input::MouseButton button) const noexcept;
    // 상대 이동 기준점이 anchor인 capture를 건다(viewport 지역 픽셀). relative면 상대 이동이다.
    void BeginCapture(Vec2 anchor, bool relative) noexcept;
    // 누름·focus 되찾음 capture의 상대 이동 여부다(UE SceneViewport.cpp 753–783행 — 커서를 숨기는
    // capture이거나 PC가 커서를 숨길 때).
    bool PressCaptureIsRelative() const noexcept;
    // UI가 처리하지 않은 사건을 라우터에 보낸다(라우터가 없으면 거짓 — 게임). 참이면 게임에 주지
    // 않는다.
    Result<bool> RouteUnhandled(ui::ScreenInputRouter* router,
                                const input::InputEvent& event) noexcept;
    // 마지막 포인터 위치다. 아직 모르면 viewport 가운데다(UE SceneViewport.cpp 1435행).
    Vec2 PointerAnchor() const noexcept;
    Vec2 ViewportCenter() const noexcept;
    // 누른 왼쪽·가운데·오른쪽 단추 묶음을 사건대로 갱신한다.
    void TrackButtons(const input::InputEvent& event) noexcept;
    // capture 중 놓음이 capture를 푸는지다(UE SceneViewport.cpp 832–860행).
    bool ReleasesCaptureOn(const input::InputEvent& event) const noexcept;
    // 창 focus를 잃었다(capture와 누른 단추를 잊는다).
    void LoseWindowFocus() noexcept;
    // 가둠·커서 숨김·상대 이동을 지금 상태에 맞춘다(바뀐 것만 host에 부른다).
    void SyncWindow() noexcept;
    // 배치하고 다시 그릴 표면 pass를 buffer에 쌓은 뒤 그리기 목록을 갱신한다(Record·
    // RecordToTexture 공용). 실패하면 부른 쪽이 DropSurfacePasses를 부른다.
    Result<void> UpdateBatch(ui::UiDrawBuffer& buffer) noexcept;
    // 이번 기록이 쌓은 표면 pass를 버린다(keep은 기록 전 pass 수). 버린 표면은 다음에 다시 그린다.
    void DropSurfacePasses(ui::UiDrawBuffer& buffer, usize keep) noexcept;
    // RouteInput 본체다(끝에 창 상태를 맞추는 것은 RouteInput이 한다).
    Result<InputRoute> RouteEvent(ObjectHandle player, const input::InputEvent& event) noexcept;
    // player는 사건의 플레이어다. UI 처리기가 그 플레이어를 지웠으면 사건은 UI 몫으로 끝난다
    // (capture·라우터·게임 몫 없음 — UE는 지우는 LocalPlayer의 InputKey 경로에서 끝난다).
    Result<InputRoute> RoutePointer(ObjectHandle player, const input::InputEvent& event,
                                    ui::ScreenInputRouter* router) noexcept;
    Result<InputRoute> RouteKey(ObjectHandle player, const input::InputEvent& event,
                                ui::ScreenInputRouter* router) noexcept;
    // 포인터 사건을 월드 위젯에 넘긴다. 화면 UI 요소가 그 자리에 있으면 넘기지 않는다(월드 위젯이
    // 누름을 잡은 동안은 넘긴다). 월드 위젯이 처리했으면 참이다.
    Result<bool> RouteWorldPointer(uint32 player, const input::InputEvent& event,
                                   bool captured) noexcept;
    bool WorldHasCapture(uint32 player, const input::InputEvent& event) noexcept;
    void LeaveWorldPointer(uint32 player, const input::InputEvent& event) noexcept;
    // 모든 플레이어의 월드 위젯 포인터를 놓는다(mouseOnly면 손가락은 둔다).
    void LeaveWorldPointers(bool mouseOnly) noexcept;
    // 화면 UI가 focus를 얻었거나 pressed(화면 UI를 눌렀다 — 그 요소가 focus를 받지 않아도)면 월드
    // 위젯의 focus를 지운다.
    void SyncWorldFocus(uint32 player, uint32 user, bool pressed = false) noexcept;
    // player의 layer 번호다. 있는 플레이어여야 한다.
    uint32 PlayerIndex(ObjectHandle player) const noexcept;
    // 창 사건을 viewport 상태(focus·capture)와 UI에 알린다(routed.userId는 정해 둔 사용자).
    Result<void> RouteWindow(const input::InputEvent& routed) noexcept;

    Allocator& allocator_;
    GameViewportHost& host_;
    ui::Application app_;
    ui::InputAdapter adapter_;
    ui::DrawBatch batch_;
    // 붙인 렌더러와 이 화면의 표면 기록기다(AttachRenderer — 둘은 함께 있거나 함께 없다).
    ui::UiRenderer* renderer_ = nullptr;
    // renderer_가 LaneUiRenderer면 그것이다.
    ui::LaneUiRenderer* laneRenderer_ = nullptr;
    UniquePtr<ui::SurfaceRecorder> surfaces_;
    uint64 surfaceFrame_ = 0;
    ui::UiStatisticsPublisher statistics_;
    // 앞 BeginFrame 뒤 기록했는지다(기록하지 않은 프레임은 한 일 0으로 낸다).
    bool recordedFrame_ = false;
    SharedPtr<ui::Overlay> root_;
    SharedPtr<ui::Overlay> players_;
    SharedPtr<ui::AnchorCanvas> fullScreen_;
    SharedPtr<ui::AnchorCanvas> overlay_;
    // 덮는 입력 층과 그 focus 요소다(overlayActive_일 때만 뜻이 있다).
    WeakPtr<ui::Element> overlayInput_;
    WeakPtr<ui::Element> overlayFocus_;
    bool overlayActive_ = false;
    // BeginOverlayInput이 끝나기 전이다(그동안의 EndOverlayInput은 미룬다).
    bool overlayBeginning_ = false;
    bool overlayEndPending_ = false;
    bool overlayBegan_ = false;
    // 층에 focus를 되돌리지 못했다고 이미 알렸다.
    bool overlayFocusWarned_ = false;
    Array<PlayerEntry> entries_;
    ViewportInputState state_;
    // Attach한 Subsystem이다(붙은 채 지워질 때 스스로 Detach — Subsystem이 놓는다).
    GameViewportUiSubsystem* attachedTo_ = nullptr;
    ViewportWorldInput* worldInput_ = nullptr;
    Vec2 lastPointer_{};
    Vec2 captureAnchor_{};
    float scale_ = 1.0f;
    uint32 width_ = 0;
    uint32 height_ = 0;
    // 누른 단추 묶음이다(MouseButton 값 번째 bit — 왼쪽·오른쪽·가운데만).
    uint8 pressedButtons_ = 0;
    bool pointerKnown_ = false;
    // 창 안의 마우스 커서 자리다(lastPointer_는 손가락 자리일 수도 있다).
    Vec2 cursorPosition_{};
    bool cursorInside_ = false;
    bool windowFocused_ = true;
    bool fullscreen_ = false;
    bool captured_ = false;
    // 걸린 capture가 상대 이동인지다(BeginCapture가 정한다).
    bool relativeCapture_ = false;
    bool mouseLocked_ = false;
    bool cursorHidden_ = false;
    bool pointerLocked_ = false;
};

} // namespace rocks
