#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectHandle.h>
#include <UiWorld/WorldWidgetPlayerView.h>
#include <UiWorld/WorldWidgetPresenter.h>
#include <World/World.h>

namespace rocks::ui {

class WorldWidgetComponent;

// World 하나의 월드 위젯(WorldWidgetComponent)을 모아 그리고 놓는다(Docs/Design/UiToolkit
// 53.11.4절). 컴포넌트가 등록될 때 스스로 들어오고 해제될 때 나간다. 호스트는 컴포넌트를 하나씩
// 부르지 않고 프레임마다 다음 순서로 부른다.
//
// 사용 예(호스트, 게임 lane, World Tick 뒤):
//   auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>();
//   (void)widgets->SetPlayerView(0, view);        // 이 프레임 장면의 시점
//   (void)widgets->PlaceScreenWidgets(viewport);  // 화면 공간 위젯 — viewport.Record 전
//   (void)widgets->Draw(frame, buffer);           // 월드 공간 위젯 — 장면 pass 전
//   ... buffer를 렌더 lane에 넘긴다 ...
//
// 월드 공간 위젯을 다시 그리는 조건(UE UWidgetComponent::ShouldDrawWidget): 보이고, 최근 500 ms
// 안에 어느 시점의 화면에 들어왔거나(TickWhenOffscreen이거나 첫 그리기면 묻지 않는다), 앞
// 그리기에서 RedrawInterval이 지났고, ManualRedraw면 RequestRedraw가 불렸다. 시점이 하나도 없으면
// 화면 밖으로 본다.
//
// 수명: 붙인 렌더러는 DetachRenderer나 World 종료까지 산다. Draw가 쌓은 pass는 이 객체가 가진
// 그리기 묶음을 가리키므로, 그 buffer를 렌더 lane에 넘기기 전에 World를 Tick하거나 컴포넌트를
// 지우지 않는다. 스레드: World의 게임 lane 전용이다.
class ROCKS_UIWORLD_API WorldWidgetSubsystem final : public WorldSubsystem {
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
    Result<void> AttachRenderer(UiRenderer& renderer) noexcept;
    // 타깃을 모두 돌려주고 렌더러를 뗀다. 마지막 Draw의 buffer를 넘긴 뒤에 부른다.
    void DetachRenderer() noexcept;

    // 플레이어(그 GameViewportUi의 layer 번호)의 시점을 정한다. 다시 부를 때까지 남는다. 오류:
    // 크기가 0이거나 유한하지 않으면 InvalidArgument, 할당 실패.
    Result<void> SetPlayerView(uint32 playerId, const WorldWidgetPlayerView& view) noexcept;
    // 그 플레이어의 시점을 지운다. 그 플레이어의 화면 공간 위젯은 다음 PlaceScreenWidgets에 빠진다.
    void ClearPlayerView(uint32 playerId) noexcept;
    // 정해 둔 시점이다. 없으면 null이고, 다음 SetPlayerView·ClearPlayerView까지 유효하다.
    const WorldWidgetPlayerView* PlayerView(uint32 playerId) const noexcept;

    // 화면 공간 위젯을 소유 플레이어 layer 아래의 월드 위젯 canvas에 놓는다. 시점이나 layer가
    // 없거나 보이지 않거나 카메라 뒤면 뗀다. 위젯 하나의 오류는 Error로 한 번 남기고 나머지를
    // 계속한다. 놓인 위젯 수를 돌려준다. 오류: 목록 할당 실패.
    Result<uint32> PlaceScreenWidgets(GameViewportUi& viewport) noexcept;

    // 월드 공간 위젯 가운데 다시 그릴 때가 된 것을 보관 타깃에 그리는 pass를 buffer에 쌓는다. 그린
    // 것이 바뀌지 않은 위젯은 pass를 쌓지 않는다. 다시 그린 위젯 수를 돌려준다. 위젯 하나가
    // 실패하면 그 위젯의 pass만 버리고 Error를 한 번 남긴 뒤 나머지를 계속한다. 오류: 목록 할당
    // 실패.
    Result<uint32> Draw(uint64 frame, UiDrawBuffer& buffer) noexcept;

    // component의 보관 타깃과 그 평면의 clip 좌표다(장면 pass가 합성한다). 아직 그리지 않았거나
    // 화면 공간이면 빈 id·NotReady다.
    UiTextureId Resource(ObjectHandle component) const noexcept;
    Result<WorldWidgetClipPlane> Project(ObjectHandle component,
                                         const Mat4d& viewProjection) const noexcept;
    // component의 마지막 프레임 통계다. 그린 적이 없으면 null이다.
    const UiFrameStatistics* Statistics(ObjectHandle component) const noexcept;

    // 컴포넌트의 등록·해제가 부른다. 오류: 할당 실패.
    Result<void> AddComponent(ObjectHandle component) noexcept;
    void RemoveComponent(ObjectHandle component) noexcept;
    usize ComponentCount() const noexcept;

private:
    struct Entry;
    struct PlayerSlot {
        uint32 playerId = 0;
        WorldWidgetPlayerView view;
    };

    Entry* FindEntry(ObjectHandle component) const noexcept;
    // 지금 목록의 handle 사본을 만든다(위젯 코드가 도는 동안 목록이 바뀐다).
    Result<void> Snapshot(Array<ObjectHandle>& handles) const noexcept;
    // 위젯 하나를 그린다. 참이면 다시 그렸다.
    Result<bool> DrawEntry(Entry& entry, WorldWidgetComponent& component, uint64 frame,
                           UiDrawBuffer& buffer) noexcept;
    bool IsOnAnyScreen(const WorldWidgetComponent& component) const noexcept;
    // 실패를 이어진 동안 한 번만 남긴다.
    void NoteOutcome(ObjectHandle component, ErrorCode error, const char* action) noexcept;
    // 순회 중에 해제된 항목을 지운다.
    void SweepRemoved() noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    UiRenderer* renderer_ = nullptr;
    Array<UniquePtr<Entry>> entries_;
    Array<PlayerSlot> views_;
    // 순회 중이다. 그동안 해제된 항목은 표시만 하고 끝에 지운다.
    bool visiting_ = false;
};

} // namespace rocks::ui

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ui::WorldWidgetSubsystem, ROCKS_UIWORLD_API)
