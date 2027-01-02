#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiWorld/ViewportWorldInput.h>
#include <UiWorld/WorldWidgetPlayerView.h>
#include <UiWorld/WorldWidgetPointer.h>
#include <UiWorld/WorldWidgetPresenter.h>
#include <World/World.h>

namespace rocks {

class GameViewportUi;

} // namespace rocks

namespace rocks::ui {

class LaneUiRenderer;
class PlayerScreenDrawer;
class WidgetEventCatalog;
class WidgetTemplate;
class WorldWidgetComponent;

// World 하나의 월드 위젯(WorldWidgetComponent)을 모아 그리고 놓는다(Docs/Design/UiToolkit
// 53.11.4절). 컴포넌트가 등록될 때 스스로 들어오고 해제될 때 나간다. 호스트는 컴포넌트를 하나씩
// 부르지 않고 프레임마다 다음 순서로 부른다.
//
// 사용 예(호스트, 게임 lane, World Tick 뒤):
//   auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>();
//   (void)widgets->AttachRenderer(uiRenderer);    // World를 시작할 때 한 번
//   (void)widgets->AttachViewport(viewport);
//   (void)widgets->SetPlayerView(0, view);        // 이 프레임 장면의 시점
//   (void)widgets->PlaceScreenWidgets();          // 화면 공간 위젯 — viewport.Record 전
//   (void)widgets->Draw(frame, buffer);           // 월드 공간 위젯 — 장면 pass 전
//   (void)buffer.AddSurfaces();                   // 창 대상 없이 pass를 닫는다
//   ... buffer를 장면보다 먼저 그리도록 렌더 lane에 넘긴다 ...
//
// 월드 공간 위젯을 다시 그리는 조건(UE UWidgetComponent::ShouldDrawWidget): 보이고, 최근 500 ms
// 안에 어느 시점의 화면에 들어왔거나(TickWhenOffscreen이거나 첫 그리기면 묻지 않는다), 앞
// 그리기에서 RedrawInterval이 지났고, ManualRedraw면 RequestRedraw가 불렸다. 시점이 하나도 없으면
// 화면 밖으로 본다.
//
// 수명: 붙인 렌더러는 DetachRenderer나 World 종료까지 산다. Draw가 쌓은 pass는 이 객체가 가진
// 그리기 묶음을 가리키므로, 그 buffer를 렌더 lane에 넘기기 전에 World를 Tick하거나 컴포넌트를
// 지우지 않는다. 스레드: World의 게임 lane 전용이다.
class ROCKS_UIWORLD_API WorldWidgetSubsystem final : public WorldSubsystem,
                                                     public ViewportWorldInput {
public:
    explicit WorldWidgetSubsystem(Allocator& allocator) noexcept;
    ~WorldWidgetSubsystem() noexcept override;

    // 모듈 시작 때 World catalog에 올리는 설명이다. 엔진 없이 만든 World는 WorldDesc::subsystems에
    // 직접 넣는다.
    static WorldSubsystemType Type() noexcept;

    void Deinitialize(World& world) noexcept override;
    Result<void> Initialize(World& world) noexcept override;

    // 월드 공간 위젯의 보관 타깃을 만들 렌더러다. 붙이지 않으면(서버·headless) Draw는 아무것도 하지
    // 않는다. 오류: 이미 붙었으면 Busy.
    //
    // 장면에 보이려면 World의 렌더 장면과 같은 RenderLane을 쓰는 LaneUiRenderer를 붙인다. 그러면
    // 그린 위젯을 입힌 면이 장면 메시로 들어간다(WorldWidgetComponent::ShowSurface). 다른
    // UiRenderer면 타깃에 그리기만 한다(시험용).
    Result<void> AttachRenderer(LaneUiRenderer& renderer) noexcept;
    Result<void> AttachRenderer(UiRenderer& renderer) noexcept;
    // 면을 장면에서 빼고 타깃을 모두 돌려준 뒤 렌더러를 뗀다. 마지막 Draw의 buffer를 넘긴 뒤에
    // 부른다.
    void DetachRenderer() noexcept;

    // 플레이어(그 GameViewportUi의 layer 번호)의 시점을 정한다. 다시 부를 때까지 남는다. 오류:
    // 크기가 0이거나 유한하지 않으면 InvalidArgument, 할당 실패.
    Result<void> SetPlayerView(uint32 playerId, const WorldWidgetPlayerView& view) noexcept;
    // 그 플레이어의 시점을 지운다. 그 플레이어의 화면 공간 위젯은 다음 PlaceScreenWidgets에 빠진다.
    void ClearPlayerView(uint32 playerId) noexcept;
    // 플레이어가 아닌 카메라가 장면을 볼 때 그 시점이다(에디터가 조종을 놓은 화면). 월드 공간
    // 위젯이 화면에 보이는지를 이 시점으로도 판단해 다시 그린다. 화면에 놓는 위젯과 상호작용은
    // 플레이어의 시점만 쓴다. ClearObserverView까지 남는다. 오류: SetPlayerView의 InvalidArgument와
    // 같다.
    Result<void> SetObserverView(const WorldWidgetPlayerView& view) noexcept;
    void ClearObserverView() noexcept;
    // 정해 둔 시점이다. 없으면 null이고, 다음 SetPlayerView·ClearPlayerView까지 유효하다.
    const WorldWidgetPlayerView* PlayerView(uint32 playerId) const noexcept;

    // 이 World의 게임 화면에 바로 그릴 것이다(Docs/Design/ScreenCanvas 3장 — ShowPlayerScreens가
    // 부른다). drawer는 null로 떼거나 World가 끝날 때까지 살아 있어야 한다. 오류: 이미 다른 것이
    // 걸려 있으면 Busy.
    Result<void> SetScreenDrawer(PlayerScreenDrawer* drawer) noexcept;

    // 걸려 있는 것이다(없으면 null).
    PlayerScreenDrawer* ScreenDrawer() const noexcept {
        return screenDrawer_;
    }

    // 이 World를 보이는 게임 화면이다. 화면 공간 위젯이 그 위에 놓이고, 화면 UI가 받지 않은
    // 포인터와 키가 receiveHardwareInput인 월드 위젯으로 온다(53.11.6절). 화면이 먼저 사라지면
    // 스스로 떨어진다. 오류: 이미 붙었거나 그 화면에 다른 World가 붙었으면 Busy.
    Result<void> AttachViewport(GameViewportUi& viewport) noexcept;
    // 화면 공간 위젯을 모두 떼고 입력을 놓는다. 붙지 않았으면 아무것도 하지 않는다.
    void DetachViewport() noexcept;

    // 화면 공간 위젯을 소유 플레이어 layer 아래의 월드 위젯 canvas에 놓는다. 시점이나 layer가
    // 없거나 보이지 않거나 카메라 뒤면 뗀다. 위젯 하나의 오류는 Error로 한 번 남기고 나머지를
    // 계속한다. 놓인 위젯 수를 돌려준다. 카메라나 위젯이 움직였을 수 있으므로 멈춘 포인터의 hover도
    // 여기서 다시 정한다. 오류: 화면이 붙지 않았으면 NotReady, 목록 할당 실패.
    Result<uint32> PlaceScreenWidgets() noexcept;

    // 월드 공간 위젯 가운데 다시 그릴 때가 된 것을 보관 타깃에 그리는 pass를 buffer에 쌓는다. 그린
    // 것이 바뀌지 않은 위젯은 pass를 쌓지 않는다. 다시 그린 위젯 수를 돌려준다. 위젯 하나가
    // 실패하면 그 위젯의 pass만 버리고 Error를 한 번 남긴 뒤 나머지를 계속한다. 오류: 목록 할당
    // 실패.
    Result<uint32> Draw(uint64 frame, UiDrawBuffer& buffer) noexcept;

    // 다음 Draw에서 월드 공간 위젯을 모두 다시 그린다(간격·수동·화면 밖을 묻지 않는다). Draw가 쌓은
    // pass를 렌더 lane에 넘기지 못했거나, 글리프를 올리지 못했거나, 거리장 글리프가 자리표시에서
    // 바뀌었을 때 부른다. 렌더 lane이 버린 대상은 Draw가 스스로 다시 그린다.
    void InvalidateSurfaces() noexcept;
    // 글자 설정이나 글꼴 언어가 바뀌었다. 위젯마다 다시 셰이핑하고 모두 다시 그린다(위젯마다
    // Application이 따로라 화면 UI의 InvalidateTextShaping과 별개다).
    void InvalidateTextShaping() noexcept;
    // 글리프·아이콘을 올려 오른 텍스처 내용 revision을 지난 것으로 친다(위젯 안의 보관 표면을 괜히
    // 다시 그리지 않게). beforeUpload는 올리기 전 UiRenderer::TextureContentRevision()이다.
    void AdvanceTextureContentSeen(uint64 beforeUpload) noexcept;

    // 붙은 렌더러와 게임 화면이다. 붙지 않았으면 null이다. World가 바뀌는 호스트가 프레임마다 보고
    // 새 World에만 붙인다.
    UiRenderer* Renderer() const noexcept {
        return renderer_;
    }

    // 붙은 LaneUiRenderer다. 없거나 다른 UiRenderer면 null이다.
    LaneUiRenderer* LaneRenderer() const noexcept {
        return laneRenderer_;
    }

    GameViewportUi* Viewport() const noexcept {
        return viewport_;
    }

    // 모든 위젯의 Element를 놓는다(위젯은 남는다). 호스트가 글꼴 서비스를 부수기 전에 부른다 —
    // Element가 셰이퍼를 쓴다. 그 뒤에 그리면 위젯이 앞 셰이퍼로 다시 만들어지므로, 글꼴을 부쉈으면
    // 이 World를 더 그리지 않는다.
    void ReleaseElements() noexcept;

    // component의 보관 타깃이다. 아직 그리지 않았거나 위젯이 바뀐 뒤 다시 그리지 않았거나 화면
    // 공간이면 빈 id다.
    UiTextureId Resource(ObjectHandle component) const noexcept;
    // component의 마지막 프레임 통계다. 그린 적이 없으면 null이다.
    const UiFrameStatistics* Statistics(ObjectHandle component) const noexcept;

    // 컴포넌트의 등록·해제가 부른다. 오류: 할당 실패.
    Result<void> AddComponent(ObjectHandle component) noexcept;
    void RemoveComponent(ObjectHandle component) noexcept;
    usize ComponentCount() const noexcept;

    // --- 위젯 에셋 준비(53.11.3절 7항) ---

    // 위젯 에셋의 사건 결합이 쓰는 카탈로그다. 게임 메서드를 부르는 결합이 있으면 World를 시작하기
    // 전에 준다(주지 않으면 WidgetEventCatalog::CreateStandard). 수명: catalog는 이 World보다 오래
    // 살아야 한다. 오류: 이미 준비를 시작했으면 Busy.
    Result<void> SetEventCatalog(const WidgetEventCatalog& catalog) noexcept;
    // component가 보일 위젯 에셋의 준비를 시작한다(WorldWidgetComponent가 부른다). 앞 준비는
    // 그만둔다. 준비되면 OnTick이 위젯을 만들어 넣고, 실패하면 Error를 남긴다. 읽기는 World의
    // ComponentAssetLoader가 묶인 AssetManager로 한다. 그 manager가 World보다 오래 살면 World
    // allocator도 다음 Pump까지 살아야 한다(WidgetTemplateLoad). 오류: 등록되지 않은 컴포넌트
    // NotFound, manager 없음 Unsupported, 빈 ID InvalidArgument, 할당 실패.
    Result<void> RequestWidget(ObjectHandle component, AssetId asset) noexcept;
    // component의 위젯이 바뀌었다(WorldWidgetComponent가 부른다). 준비를 그만두고, 새 위젯을 처음
    // 그리는 것으로 본다.
    void OnWidgetChanged(ObjectHandle component) noexcept;
    // component의 위젯 에셋을 준비하고 있는지다.
    bool IsPreparingWidget(ObjectHandle component) const noexcept;
    // 준비된 위젯을 컴포넌트에 넣는다. 멈춘 World에서도 불린다.
    bool IsTickable() const noexcept override;
    bool TickWhenPaused() const noexcept override;
    void OnTick(World& world, const TickContext& context) noexcept override;

    // --- ViewportWorldInput(GameViewportUi가 부른다) ---

    Result<bool> RoutePointer(uint32 player, uint32 user,
                              const PointerEvent& event) noexcept override;
    bool HasPointerCapture(uint32 player, uint32 user, PointerSource source,
                           uint32 pointer) noexcept override;
    void LeavePointer(uint32 player, PointerSource source, uint32 pointer) noexcept override;
    void LeavePointers(uint32 player) noexcept override;
    Result<bool> RouteKey(uint32 player, uint32 user,
                          const input::InputEvent& event) noexcept override;
    Result<void> NoteGamepad(uint32 player, uint32 user,
                             const input::InputEvent& event) noexcept override;
    bool HasFocus(uint32 player) const noexcept override;
    void ClearFocus(uint32 player, uint32 user) noexcept override;
    void ReleasePlayers() noexcept override;
    void OnViewportDestroyed() noexcept override;

private:
    struct Entry;
    struct Designs;
    struct PlayerSlot {
        uint32 playerId = 0;
        WorldWidgetPlayerView view;
    };

    // 한 플레이어 포인터의 상태다.
    struct PointerSlot {
        uint32 player = 0;
        uint32 user = 0;
        WorldWidgetPointer pointer;
        // viewport 픽셀 자리와, 마지막으로 위젯에 알린 위젯 좌표다.
        Vec2 position{};
        Vec2 local{};
        // 화면 UI에 가리거나 잡히지 않고 장면 위에 있는지다.
        bool overScene = false;
    };

    struct FocusSlot {
        uint32 player = 0;
        uint32 user = 0;
        WorldWidgetFocus focus;
    };

    Entry* FindEntry(ObjectHandle component) const noexcept;
    PointerSlot* FindPointer(uint32 player, PointerSource source, uint32 pointer) noexcept;
    Result<PointerSlot*> EnsurePointer(uint32 player, uint32 user, PointerSource source,
                                       uint32 pointer) noexcept;
    Result<FocusSlot*> EnsureFocus(uint32 player, uint32 user) noexcept;
    // slot.position을 지나는 광선이 맞힌, 입력을 받는 위젯을 가리키게 하고 위젯 좌표를 정한다. 위젯
    // 처리기가 목록을 바꿀 수 있으므로 slot은 목록 밖의 사본이다.
    void AimPointer(PointerSlot& slot) noexcept;
    // 사본을 목록에 되돌려 놓는다. 그 사이 지워진 칸이면 버린다.
    void StorePointer(const PointerSlot& slot) noexcept;
    // 멈춘 마우스 아래의 위젯이 움직였으면 hover를 고친다.
    void RefreshPointers() noexcept;
    // 위젯 에셋을 읽는 길과 template 캐시를 처음 쓸 때 만든다. 오류: Unsupported, OutOfMemory.
    Result<Designs*> EnsureDesigns() noexcept;
    // 준비된 template으로 위젯을 만들어 컴포넌트에 넣는다. 만드는 동안 게임 코드가 위젯을 바꾸거나
    // 준비를 그만두거나 컴포넌트를 지웠으면 버린다.
    Result<void> InstallWidget(ObjectHandle component, const WidgetTemplate& design) noexcept;
    // 지금 목록의 handle 사본을 만든다(위젯 코드가 도는 동안 목록이 바뀐다).
    Result<void> Snapshot(Array<ObjectHandle>& handles) const noexcept;
    // 지금 그릴 때가 됐는지다. 화면에 들어온 시각과 시계 바꿈도 여기서 적는다.
    bool ShouldDraw(Entry& entry, const WorldWidgetComponent& component) const noexcept;
    // 위젯 하나를 그린다. 참이면 다시 그렸다.
    Result<bool> DrawEntry(Entry& entry, WorldWidgetComponent& component, uint64 frame,
                           UiDrawBuffer& buffer) noexcept;
    // 그린 타깃을 component의 면에 입혀 장면에 보인다. 오류: ShowSurface의 오류.
    Result<void> ShowEntry(const Entry& entry, WorldWidgetComponent& component) noexcept;
    bool IsOnAnyScreen(const WorldWidgetComponent& component) const noexcept;
    // 실패를 이어진 동안 한 번만 남긴다.
    void NoteOutcome(ObjectHandle component, ErrorCode error, const char* action) noexcept;
    // 순회 중에 해제된 항목을 지운다.
    void SweepRemoved() noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    UiRenderer* renderer_ = nullptr;
    // renderer_가 LaneUiRenderer면 그것이다(장면이 쓸 렌더 handle을 준다).
    LaneUiRenderer* laneRenderer_ = nullptr;
    const WidgetEventCatalog* events_ = nullptr;
    // entries_의 준비가 이 캐시를 쓰므로 뒤에 사라져야 한다.
    UniquePtr<Designs> designs_;
    Array<UniquePtr<Entry>> entries_;
    Array<PlayerSlot> views_;
    // 플레이어가 아닌 카메라의 시점이다.
    Optional<WorldWidgetPlayerView> observerView_;
    PlayerScreenDrawer* screenDrawer_ = nullptr;
    GameViewportUi* viewport_ = nullptr;
    Array<PointerSlot> pointers_;
    Array<FocusSlot> focuses_;
    // ReleasePlayers와 ClearFocus가 불린 횟수다. 위젯 처리기가 도는 동안 바뀌었으면 들고 있던
    // 사본의 누름과 focus를 목록에 되돌리지 않고 놓는다.
    uint32 releaseCount_ = 0;
    uint32 focusClearCount_ = 0;
    // 순회 중이다. 그동안 해제된 항목은 표시만 하고 끝에 지운다.
    bool visiting_ = false;
};

} // namespace rocks::ui

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ui::WorldWidgetSubsystem, ROCKS_UIWORLD_API)
