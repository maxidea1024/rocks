#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWorld/GameViewportHost.h>
#include <UiWorld/InputRoute.h>
#include <UiWorld/ViewportInputState.h>

namespace rocks {

// 게임 창 하나의 UI다(UE UGameViewportClient의 viewport overlay·플레이어 layer·입력 상태와
// FSceneViewport의 capture — Docs/Design/UiToolkit 51.5절). 호스트가 게임 창마다 하나 만들어
// GameViewportUiSubsystem에 건다.
//
// 구조: 자기 Application(창 하나)의 root Overlay에 아래에서부터 플레이어 layer 묶음과 전체 화면
// canvas를 쌓는다(UE 전체 화면 canvas는 ZOrder + 10). 분할 화면이 없는 지금 플레이어 영역은 모두
// 창 전체다.
//
// 그리기: 게임 lane에서 Record가 창 대상 그리기 목록을 draw buffer에 더하고 호스트가
// RecordWindows로 넘긴다(Sandbox ScreenOverlay와 같은 경로).
//
// 입력: RouteInput이 플레이어의 입력 사건 하나를 UI와 게임 중 어디로 보낼지 정한다. 판정 순서는
// 입력 무시 → capture 중 포인터 → UI 먼저다. capture는 UE FSceneViewport처럼 누름·놓음·창 focus
// 상실의 상태 기계이고, 창 기능(커서·가둠·상대 이동)은 GameViewportHost로 부른다.
//
// 사용 예(호스트, 게임 lane):
//   GameViewportUi viewport(allocator, windowHost);
//   REQUIRE(viewport.Create());
//   (void)viewport.Resize(width, height, scale);
//   (void)subsystem.Attach(viewport);
//   viewport.BeginFrame();
//   auto route = viewport.RouteInput(player, event);   // ToGame이면 게임 입력에 넣는다
//   (void)viewport.Record(window, *buffer);
//
// 수명: host와 allocator는 이 객체보다 오래 산다. 붙은 Widget의 ObjectRegistry도 이 객체보다
// 오래 살아야 한다(미룬 해체 대기열이 UserWidget을 붙잡는다). 지우기 전에 Subsystem에서 Detach한다.
// 스레드: 게임 lane 전용이다.
class ROCKS_UIWORLD_API GameViewportUi final {
public:
    // 전체 화면 canvas의 Overlay z 순서다(UE GameViewportSubsystem.cpp 192행 ZOrder + 10).
    static constexpr int32 FullScreenZOrder = 10;

    GameViewportUi(Allocator& allocator, GameViewportHost& host,
                   const ViewportInputState& initial = {}) noexcept;
    // root를 떼고 Application을 닫는다(미룬 해체 통지를 돌린다 — UiToolkit 21.4절).
    ~GameViewportUi() noexcept;
    GameViewportUi(const GameViewportUi&) = delete;
    GameViewportUi& operator=(const GameViewportUi&) = delete;

    // root Overlay·플레이어 layer 묶음·전체 화면 canvas를 만든다. 두 번 부르면 Busy, 할당 실패는
    // 그 오류다.
    Result<void> Create() noexcept;

    // 창 client 크기(픽셀)와 UI 배율이다. UI 좌표 = 픽셀 / 배율. 0 크기, 유한하지 않거나 0 이하
    // 배율은 InvalidArgument다.
    Result<void> Resize(uint32 width, uint32 height, float scale) noexcept;
    // 창이 전체 화면인지다(LockInFullscreen 판정).
    void SetFullscreen(bool fullscreen) noexcept;
    // 창 입력 focus다. 잃으면 capture를 푼다(UE 영구 capture도 focus 상실에서 푼다).
    void SetWindowFocused(bool focused) noexcept;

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
    // 플레이어의 UI 사용자 번호(Application user)다. 없으면 NotFound다.
    Result<uint32> PlayerUser(ObjectHandle player) const noexcept;
    // 모든 플레이어 layer 위의 전체 화면 canvas다(만들기 전 null).
    const SharedPtr<ui::AnchorCanvas>& FullScreenLayer() const noexcept;
    ui::Application& App() noexcept;

    // 프레임을 시작한다(미룬 해체 통지가 여기서 돈다 — 21.4절). 입력 라우팅 전에 부른다.
    void BeginFrame() noexcept;
    // 배치·그리기 목록을 갱신해 창 대상(window)을 buffer에 더한다. buffer는 다음 RecordWindows까지
    // 이 객체의 그리기 묶음을 가리킨다. 오류: 만들기 전이거나 크기가 없으면 NotReady, 배치·그리기·
    // 버퍼 오류는 그 오류.
    Result<void> Record(ui::UiWindowSurfaceId window, ui::UiDrawBuffer& buffer) noexcept;

    // player의 입력 사건 하나를 보낸다. 마우스·터치·키·문자·패드는 UI(InputAdapter)와 게임 중
    // 어디로 갈지 정하고, 창 사건(focus 상실·capture 상실·마우스 떠남·테두리 누름)은 UI에 알린 뒤
    // ToGame이다 (게임 입력 상태도 정리해야 한다). 오류: 없는 플레이어 NotFound, UI 라우팅 오류.
    Result<InputRoute> RouteInput(ObjectHandle player, const input::InputEvent& event) noexcept;

    // 입력 상태를 바꾼다(마지막으로 쓴 쪽이 이긴다 — UE ApplyInputMode가 viewport 하나를 바꾼다).
    // 입력 무시를 켜거나 capture 모드가 없음이 되면 걸린 capture를 푼다. 잠금은 새 모드대로 다시
    // 건다.
    void SetInputState(const ViewportInputState& state) noexcept;
    const ViewportInputState& InputState() const noexcept;
    // 걸린 capture를 푼다(UE SlateOperations.ReleaseMouseCapture — UiOnly·GameAndUi 적용).
    void ReleaseCapture() noexcept;
    // 창 focus가 있으면 지금 capture한다(UE GameOnly의 UseHighPrecisionMouseMovement). 입력 무시나
    // capture 없음 모드면 아무것도 하지 않는다.
    void CaptureNow() noexcept;
    bool IsCaptured() const noexcept;
    // 그 플레이어의 UI focus를 비운다(viewport focus — UE GameOnly SetUserFocus(viewport)). 없는
    // 플레이어는 NotFound다.
    Result<void> ClearUserFocus(ObjectHandle player) noexcept;

private:
    struct PlayerEntry {
        ObjectHandle player;
        SharedPtr<ui::AnchorCanvas> layer;
        uint32 user = 0;
    };

    const PlayerEntry* FindPlayer(ObjectHandle player) const noexcept;
    uint32 FreeUser() const noexcept;
    bool CaptureStartsOn(input::MouseButton button) const noexcept;
    void BeginCapture(input::MouseButton button) noexcept;
    // 가둠·커서 숨김·상대 이동을 지금 상태에 맞춘다(바뀐 것만 host에 부른다).
    void SyncWindow() noexcept;
    Result<InputRoute> RoutePointer(const input::InputEvent& event) noexcept;
    Result<InputRoute> RouteKey(const input::InputEvent& event) noexcept;

    Allocator& allocator_;
    GameViewportHost& host_;
    ui::Application app_;
    ui::InputAdapter adapter_;
    ui::DrawBatch batch_;
    SharedPtr<ui::Overlay> root_;
    SharedPtr<ui::Overlay> players_;
    SharedPtr<ui::AnchorCanvas> fullScreen_;
    Array<PlayerEntry> entries_;
    ViewportInputState state_;
    input::MouseButton captureButton_ = input::MouseButton::Left;
    Vec2 lastPointer_{};
    float scale_ = 1.0f;
    uint32 width_ = 0;
    uint32 height_ = 0;
    bool windowFocused_ = true;
    bool fullscreen_ = false;
    bool captured_ = false;
    bool mouseLocked_ = false;
    bool cursorHidden_ = false;
    bool pointerLocked_ = false;
};

} // namespace rocks
