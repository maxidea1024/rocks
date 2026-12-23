#include <UiWorld/WorldWidgetSubsystem.h>

#include "WorldWidgetCVars.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Physics/WorldCollision.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ui::WorldWidgetSubsystem)

namespace rocks::ui {

namespace {

constexpr LogCategory LogWorldWidgetSubsystem{"UiWorld.WorldWidget"};

// 마지막으로 화면에 들어온 뒤 이 시간이 지나면 화면 밖으로 본다(UE ShouldDrawWidget
// RenderTimeThreshold 0.5초).
constexpr double WorldWidgetOffscreenSeconds = 0.5;
constexpr double WorldWidgetMillisecondsPerSecond = 1000.0;
// 플레이어 포인터 광선의 길이(cm)다(UE PlayerController HitResultTraceDistance).
constexpr double WorldWidgetPointerReach = 100000.0;

constinit CVar<bool> WorldWidgetZOrderVar =
    cvar::Var("ui.world_widget_z_order", true)
        .Help("Orders screen space world widgets by their distance to the camera; false keeps "
              "registration order and batches better (UE Slate.WorldWidgetZOrder).");

} // namespace

Result<void> RegisterWorldWidgetCVars(config::ConfigContext& context) noexcept {
    return context.Register(WorldWidgetZOrderVar);
}

struct WorldWidgetSubsystem::Entry {
    ObjectHandle component;
    UniquePtr<WorldWidgetPresenter> presenter;
    // 앞 그리기의 시계 값(초)이다(그 시계는 timing).
    double lastDraw = 0.0;
    // 위젯 창에 준 누적 시각이다. 시계를 바꿔도 줄지 않는다.
    double windowTime = 0.0;
    // 마지막으로 화면에 들어온 실제 시각이다.
    double lastSeen = 0.0;
    WidgetTimingPolicy timing = WidgetTimingPolicy::RealTime;
    bool drawn = false;
    bool seen = false;
    bool failing = false;
    bool removed = false;
};

WorldWidgetSubsystem::WorldWidgetSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), views_(allocator), pointers_(allocator),
      focuses_(allocator) {
}

WorldWidgetSubsystem::~WorldWidgetSubsystem() noexcept = default;

WorldSubsystemType WorldWidgetSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<WorldWidgetSubsystem>();
    type.name = "WorldWidget";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<WorldWidgetSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> WorldWidgetSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void WorldWidgetSubsystem::Deinitialize(World&) noexcept {
    DetachViewport();
    entries_.Clear();
    views_.Clear();
    renderer_ = nullptr;
    world_ = nullptr;
}

Result<void> WorldWidgetSubsystem::AttachRenderer(UiRenderer& renderer) noexcept {
    if (renderer_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    renderer_ = &renderer;
    return Result<void>::Success();
}

void WorldWidgetSubsystem::DetachRenderer() noexcept {
    for (auto& entry : entries_) {
        entry->presenter.Reset();
        // 새 렌더러에서는 처음부터 다시 그린다.
        entry->drawn = false;
    }

    renderer_ = nullptr;
}

Result<void> WorldWidgetSubsystem::SetPlayerView(uint32 playerId,
                                                 const WorldWidgetPlayerView& view) noexcept {
    if (!view.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (auto& slot : views_) {
        if (slot.playerId == playerId) {
            slot.view = view;
            return Result<void>::Success();
        }
    }

    return views_.TryPushBack(PlayerSlot{playerId, view});
}

void WorldWidgetSubsystem::ClearPlayerView(uint32 playerId) noexcept {
    for (usize index = 0; index < views_.Size(); ++index) {
        if (views_[index].playerId == playerId) {
            (void)views_.TryRemoveAt(index);
            return;
        }
    }
}

const WorldWidgetPlayerView* WorldWidgetSubsystem::PlayerView(uint32 playerId) const noexcept {
    for (const auto& slot : views_) {
        if (slot.playerId == playerId) {
            return &slot.view;
        }
    }

    return nullptr;
}

WorldWidgetSubsystem::Entry*
WorldWidgetSubsystem::FindEntry(ObjectHandle component) const noexcept {
    for (const auto& entry : entries_) {
        if (!entry->removed && entry->component == component) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<void> WorldWidgetSubsystem::AddComponent(ObjectHandle component) noexcept {
    if (FindEntry(component) != nullptr) {
        return Result<void>::Success();
    }

    auto entry = UniquePtr<Entry>::TryMake(allocator_);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    entry.Value()->component = component;
    return entries_.TryPushBack(Move(entry.Value()));
}

void WorldWidgetSubsystem::RemoveComponent(ObjectHandle component) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->removed || entries_[index]->component != component) {
            continue;
        }

        // 순회 중이면 지금 그리는 위젯의 표면일 수 있다.
        if (visiting_) {
            entries_[index]->removed = true;
        } else {
            (void)entries_.TryRemoveAt(index);
        }

        return;
    }
}

usize WorldWidgetSubsystem::ComponentCount() const noexcept {
    usize count = 0;
    for (const auto& entry : entries_) {
        count += entry->removed ? 0 : 1;
    }

    return count;
}

void WorldWidgetSubsystem::SweepRemoved() noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1]->removed) {
            (void)entries_.TryRemoveAt(index - 1);
        }
    }
}

Result<void> WorldWidgetSubsystem::Snapshot(Array<ObjectHandle>& handles) const noexcept {
    if (auto reserved = handles.TryReserve(entries_.Size()); !reserved) {
        return reserved;
    }

    for (const auto& entry : entries_) {
        (void)handles.TryPushBack(entry->component);
    }

    return Result<void>::Success();
}

void WorldWidgetSubsystem::NoteOutcome(ObjectHandle component, ErrorCode error,
                                       const char* action) noexcept {
    Entry* entry = FindEntry(component);
    if (entry == nullptr) {
        return;
    }

    if (error != ErrorCode::None && !entry->failing) {
        Log::Error(LogWorldWidgetSubsystem,
                   "World widget component #{Slot} could not be {Action}: {Error}", component.slot,
                   action, ErrorCodeName(error));
    }

    entry->failing = error != ErrorCode::None;
}

Result<uint32> WorldWidgetSubsystem::PlaceScreenWidgets() noexcept {
    if (world_ == nullptr || viewport_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    if (visiting_) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    GameViewportUi& viewport = *viewport_;

    Array<ObjectHandle> handles(allocator_);
    if (auto copied = Snapshot(handles); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    const bool order = FindInputIconSettings(world_->Settings()) != nullptr
                           ? WorldWidgetZOrderVar.Get()
                           : WorldWidgetZOrderVar.DefaultValue();
    visiting_ = true;
    ROCKS_ON_SCOPE_EXIT {
        visiting_ = false;
        SweepRemoved();
    };
    auto& objects = world_->Objects();
    const auto access = world_->Access();
    ObjectAccessScope scope(access);
    uint32 placed = 0;
    for (const ObjectHandle handle : handles) {
        auto borrowed = objects.ResolveForWrite<WorldWidgetComponent>(access, handle);
        if (!borrowed) {
            continue;
        }

        auto& component = *borrowed.Value().Get().Value();
        if (!component.IsScreenSpace()) {
            continue;
        }

        const WorldWidgetPlayerView* view = PlayerView(component.PlayerId());
        if (view == nullptr || component.GetWidget().IsNull()) {
            component.RemoveFromScreen();
            continue;
        }

        auto layer = viewport.EnsureWorldWidgetLayer(component.PlayerId());
        if (!layer) {
            component.RemoveFromScreen();
            // 그 플레이어가 아직 없는 것은 오류가 아니다.
            NoteOutcome(handle,
                        layer.Error() == ErrorCode::NotFound ? ErrorCode::None : layer.Error(),
                        "placed on the screen");
            continue;
        }

        auto shown = component.ProjectToPlayer(component.PlayerId(), *view, viewport.Scale(), order,
                                               layer.Value());
        NoteOutcome(handle, shown ? ErrorCode::None : shown.Error(), "placed on the screen");
        placed += shown && shown.Value() ? 1 : 0;
    }

    RefreshPointers();
    return Result<uint32>::Success(placed);
}

Result<void> WorldWidgetSubsystem::AttachViewport(GameViewportUi& viewport) noexcept {
    if (viewport_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto linked = viewport.SetWorldInput(this); !linked) {
        return linked;
    }

    viewport_ = &viewport;
    return Result<void>::Success();
}

void WorldWidgetSubsystem::DetachViewport() noexcept {
    if (viewport_ == nullptr) {
        return;
    }

    (void)viewport_->SetWorldInput(nullptr);
    OnViewportDestroyed();
}

void WorldWidgetSubsystem::OnViewportDestroyed() noexcept {
    ReleasePlayers();
    viewport_ = nullptr;
    ObjectAccessScope scope(world_->Access());
    for (const auto& entry : entries_) {
        auto component = world_->Objects().ResolveForWrite<WorldWidgetComponent>(world_->Access(),
                                                                                 entry->component);
        if (component) {
            component.Value().Get().Value()->RemoveFromScreen();
        }
    }
}

void WorldWidgetSubsystem::ReleasePlayers() noexcept {
    ObjectAccessScope scope(world_->Access());
    // 놓는 동안 처리기가 목록을 바꿀 수 있어 먼저 비운다.
    Array<PointerSlot> pointers = Move(pointers_);
    Array<FocusSlot> focuses = Move(focuses_);
    pointers_ = Array<PointerSlot>(allocator_);
    focuses_ = Array<FocusSlot>(allocator_);
    for (auto& slot : pointers) {
        slot.pointer.Reset(*world_, slot.user);
    }

    for (auto& slot : focuses) {
        slot.focus.MoveTo(*world_, slot.user, {});
    }
}

WorldWidgetSubsystem::PointerSlot*
WorldWidgetSubsystem::FindPointer(uint32 player, PointerSource source, uint32 pointer) noexcept {
    for (auto& slot : pointers_) {
        if (slot.player == player && slot.pointer.Source() == source &&
            slot.pointer.Index() == pointer) {
            return &slot;
        }
    }

    return nullptr;
}

Result<WorldWidgetSubsystem::PointerSlot*>
WorldWidgetSubsystem::EnsurePointer(uint32 player, uint32 user, PointerSource source,
                                    uint32 pointer) noexcept {
    if (auto* found = FindPointer(player, source, pointer)) {
        return Result<PointerSlot*>::Success(found);
    }

    PointerSlot fresh;
    fresh.player = player;
    fresh.user = user;
    fresh.pointer = WorldWidgetPointer(source, pointer);
    if (auto added = pointers_.TryPushBack(fresh); !added) {
        return Result<PointerSlot*>::Failure(added.Error());
    }

    return Result<PointerSlot*>::Success(&pointers_[pointers_.Size() - 1]);
}

Result<WorldWidgetSubsystem::FocusSlot*> WorldWidgetSubsystem::EnsureFocus(uint32 player,
                                                                           uint32 user) noexcept {
    for (auto& slot : focuses_) {
        if (slot.player == player) {
            return Result<FocusSlot*>::Success(&slot);
        }
    }

    if (auto added = focuses_.TryPushBack(FocusSlot{player, user, {}}); !added) {
        return Result<FocusSlot*>::Failure(added.Error());
    }

    return Result<FocusSlot*>::Success(&focuses_[focuses_.Size() - 1]);
}

void WorldWidgetSubsystem::StorePointer(const PointerSlot& slot) noexcept {
    if (auto* kept = FindPointer(slot.player, slot.pointer.Source(), slot.pointer.Index())) {
        *kept = slot;
    }
}

void WorldWidgetSubsystem::RefreshPointers() noexcept {
    for (usize index = 0; index < pointers_.Size(); ++index) {
        PointerSlot slot = pointers_[index];
        if (slot.pointer.Source() != PointerSource::Mouse || !slot.overScene ||
            viewport_ == nullptr) {
            continue;
        }

        // 그 사이 화면 UI가 위에 열렸으면 떠난다.
        if (!slot.pointer.HasCapture(*world_, slot.user) &&
            viewport_->App().HitTest(slot.position) != nullptr) {
            LeavePointer(slot.player, PointerSource::Mouse, slot.pointer.Index());
            continue;
        }

        const ObjectHandle hovered = slot.pointer.Hovered();
        const Vec2 local = slot.local;
        AimPointer(slot);
        StorePointer(slot);
        // 위젯이나 카메라가 움직였을 때만 이동을 합성한다(UE는 프레임마다 합성한다).
        if (slot.pointer.Hovered() != hovered || slot.local != local) {
            (void)slot.pointer.Route(*world_, slot.user, {PointerEventType::Move, {}});
        }
    }
}

void WorldWidgetSubsystem::AimPointer(PointerSlot& slot) noexcept {
    ObjectHandle target;
    Vec3d origin, direction;
    const WorldWidgetPlayerView* view = PlayerView(slot.player);
    if (view != nullptr && view->RayThrough(slot.position, origin, direction)) {
        slot.pointer.SetRay(origin, direction);
        HitResult hit;
        // 가까운 것 하나만 본다. 장면 물체가 가리면 위젯은 받지 않는다.
        if (LineTraceFirst(*world_, origin, origin + direction * WorldWidgetPointerReach,
                           QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit)) {
            auto component =
                world_->Objects().Resolve<WorldWidgetComponent>(world_->Access(), hit.component);
            if (component) {
                const auto& widget = *component.Value().Get().Value();
                const Vec3d forward = widget.WorldMatrix().TransformVector({1, 0, 0});
                const bool front = Dot(forward, direction) < 0;
                const bool running =
                    !world_->IsFramePaused() || widget.GetTickSettings().tickWhenPaused;
                if (front && running && !widget.IsScreenSpace() && widget.ReceivesHardwareInput() &&
                    widget.IsEnabled() && widget.IsVisible() && !widget.GetWidget().IsNull()) {
                    target = hit.component;
                    if (auto local = widget.RayToLocal(origin, direction)) {
                        slot.local = local.Value();
                    }
                }
            }
        }
    }

    (void)slot.pointer.SetHovered(*world_, slot.user, target);
}

Result<bool> WorldWidgetSubsystem::RoutePointer(uint32 player, uint32 user,
                                                const PointerEvent& event) noexcept {
    ObjectAccessScope scope(world_->Access());
    auto ensured = EnsurePointer(player, user, event.source, event.pointerId);
    if (!ensured) {
        return Result<bool>::Failure(ensured.Error());
    }

    // 위젯 처리기가 플레이어를 지우면 목록이 바뀐다. 사본으로 보내고 끝난 뒤 되돌려 놓는다.
    PointerSlot slot = *ensured.Value();
    WorldWidgetPointer& pointer = slot.pointer;
    slot.position = event.position;
    slot.overScene = true;
    AimPointer(slot);
    auto routed = Result<bool>::Success(false);
    if (event.type == PointerEventType::Down) {
        auto held = EnsureFocus(player, user);
        if (!held) {
            return Result<bool>::Failure(held.Error());
        }

        WorldWidgetFocus focus = held.Value()->focus;
        if (pointer.Hovered().IsNull()) {
            // 위젯이 아닌 곳을 눌렀다.
            focus.MoveTo(*world_, user, {});
        } else {
            routed = pointer.Press(*world_, user, focus, event.button, event.clickCount);
        }

        for (auto& entry : focuses_) {
            if (entry.player == player && entry.user == user) {
                entry.focus = focus;
            }
        }
    } else {
        routed = pointer.Route(*world_, user, event);
    }

    // 뗀 손가락은 아무것도 가리키지 않는다.
    if (event.source == PointerSource::Touch &&
        (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel)) {
        pointer.Reset(*world_, user);
        slot.overScene = false;
    }

    StorePointer(slot);
    return routed;
}

bool WorldWidgetSubsystem::HasPointerCapture(uint32 player, uint32 user, PointerSource source,
                                             uint32 pointer) noexcept {
    auto* slot = FindPointer(player, source, pointer);
    if (slot == nullptr) {
        return false;
    }

    ObjectAccessScope scope(world_->Access());
    return slot->pointer.HasCapture(*world_, user);
}

void WorldWidgetSubsystem::LeavePointer(uint32 player, PointerSource source,
                                        uint32 pointer) noexcept {
    const auto* found = FindPointer(player, source, pointer);
    if (found == nullptr || !found->overScene) {
        return;
    }

    ObjectAccessScope scope(world_->Access());
    PointerSlot slot = *found;
    slot.overScene = false;
    slot.pointer.Reset(*world_, slot.user);
    StorePointer(slot);
}

void WorldWidgetSubsystem::LeavePointers(uint32 player) noexcept {
    for (usize index = 0; index < pointers_.Size(); ++index) {
        if (pointers_[index].player == player) {
            LeavePointer(player, pointers_[index].pointer.Source(),
                         pointers_[index].pointer.Index());
        }
    }
}

Result<bool> WorldWidgetSubsystem::RouteKey(uint32 player, uint32 user,
                                            const input::InputEvent& event) noexcept {
    ObjectAccessScope scope(world_->Access());
    for (const auto& slot : focuses_) {
        if (slot.player == player) {
            WorldWidgetFocus focus = slot.focus;
            return focus.RouteKey(*world_, user, event);
        }
    }

    return Result<bool>::Success(false);
}

bool WorldWidgetSubsystem::HasFocus(uint32 player) const noexcept {
    for (const auto& slot : focuses_) {
        if (slot.player != player || slot.focus.Component().IsNull()) {
            continue;
        }

        // 위젯이 사라졌거나 스스로 focus를 놓았으면 없는 것이다.
        ObjectAccessScope scope(world_->Access());
        auto component = world_->Objects().ResolveForWrite<WorldWidgetComponent>(
            world_->Access(), slot.focus.Component());
        return component &&
               component.Value().Get().Value()->WindowApplication().GetFocus(slot.user);
    }

    return false;
}

void WorldWidgetSubsystem::ClearFocus(uint32 player, uint32 user) noexcept {
    ObjectAccessScope scope(world_->Access());
    for (auto& slot : focuses_) {
        if (slot.player == player) {
            slot.focus.MoveTo(*world_, user, {});
        }
    }
}

bool WorldWidgetSubsystem::IsOnAnyScreen(const WorldWidgetComponent& component) const noexcept {
    for (const auto& slot : views_) {
        if (slot.view.MightSee(component.Bounds())) {
            return true;
        }
    }

    return false;
}

Result<bool> WorldWidgetSubsystem::DrawEntry(Entry& entry, WorldWidgetComponent& component,
                                             uint64 frame, UiDrawBuffer& buffer) noexcept {
    const GameClock& clock = world_->Clock();
    const double real = clock.UnscaledTimeSeconds();
    if (IsOnAnyScreen(component)) {
        entry.seen = true;
        entry.lastSeen = real;
    }

    const WidgetTimingPolicy timing = component.TimingPolicy();
    const double now = timing == WidgetTimingPolicy::GameTime ? clock.GameTimeSeconds() : real;
    if (entry.timing != timing) {
        // 다른 시계의 값과는 뺄 수 없다. 지금부터 다시 잰다.
        entry.timing = timing;
        entry.lastDraw = now;
    }

    const bool recent = entry.seen && real - entry.lastSeen <= WorldWidgetOffscreenSeconds;
    const double interval = component.RedrawInterval() / WorldWidgetMillisecondsPerSecond;
    if (!component.IsEnabled() || !component.IsVisible() || component.GetWidget().IsNull() ||
        (entry.drawn && !recent && !component.TicksWhenOffscreen()) ||
        (entry.drawn && now - entry.lastDraw < interval) ||
        (component.IsManualRedraw() && !component.IsRedrawRequested())) {
        if (entry.presenter) {
            entry.presenter->SkipFrame();
        }

        return Result<bool>::Success(false);
    }

    if (!entry.presenter) {
        auto made = UniquePtr<WorldWidgetPresenter>::TryMake(allocator_, allocator_, *renderer_);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        entry.presenter = Move(made.Value());
    }

    const double delta = entry.drawn && now > entry.lastDraw ? now - entry.lastDraw : 0.0;
    const usize before = buffer.PendingPassCount();
    // 그리는 동안 다시 부탁하면 다음 프레임에 그린다.
    component.TakeRedrawRequest();
    auto prepared =
        entry.presenter->Prepare(component, frame, {entry.windowTime + delta, delta}, buffer);
    if (!prepared) {
        buffer.DiscardPending(before);
        component.RequestRedraw();
        return prepared;
    }

    entry.windowTime += delta;
    entry.lastDraw = now;
    entry.drawn = true;
    return prepared;
}

Result<uint32> WorldWidgetSubsystem::Draw(uint64 frame, UiDrawBuffer& buffer) noexcept {
    if (world_ == nullptr || visiting_) {
        return Result<uint32>::Failure(world_ == nullptr ? ErrorCode::NotReady : ErrorCode::Busy);
    }

    if (renderer_ == nullptr) {
        return Result<uint32>::Success(0);
    }

    Array<ObjectHandle> handles(allocator_);
    if (auto copied = Snapshot(handles); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    visiting_ = true;
    ROCKS_ON_SCOPE_EXIT {
        visiting_ = false;
        SweepRemoved();
    };
    auto& objects = world_->Objects();
    const auto access = world_->Access();
    ObjectAccessScope scope(access);
    uint32 drawn = 0;
    for (const ObjectHandle handle : handles) {
        Entry* entry = FindEntry(handle);
        auto borrowed = objects.ResolveForWrite<WorldWidgetComponent>(access, handle);
        if (entry == nullptr || !borrowed) {
            continue;
        }

        auto& component = *borrowed.Value().Get().Value();
        if (component.IsScreenSpace()) {
            continue;
        }

        auto result = DrawEntry(*entry, component, frame, buffer);
        NoteOutcome(handle, result ? ErrorCode::None : result.Error(), "drawn");
        drawn += result && result.Value() ? 1 : 0;
    }

    return Result<uint32>::Success(drawn);
}

UiTextureId WorldWidgetSubsystem::Resource(ObjectHandle component) const noexcept {
    const Entry* entry = FindEntry(component);
    return entry != nullptr && entry->presenter ? entry->presenter->Resource() : UiTextureId{};
}

Result<WorldWidgetClipPlane>
WorldWidgetSubsystem::Project(ObjectHandle component, const Mat4d& viewProjection) const noexcept {
    const Entry* entry = FindEntry(component);
    if (entry == nullptr || !entry->presenter) {
        return Result<WorldWidgetClipPlane>::Failure(ErrorCode::NotReady);
    }

    const auto access = world_->Access();
    ObjectAccessScope scope(access);
    auto borrowed = world_->Objects().Resolve<WorldWidgetComponent>(access, component);
    if (!borrowed) {
        return Result<WorldWidgetClipPlane>::Failure(borrowed.Error());
    }

    return entry->presenter->Project(*borrowed.Value().Get().Value(), viewProjection);
}

const UiFrameStatistics* WorldWidgetSubsystem::Statistics(ObjectHandle component) const noexcept {
    const Entry* entry = FindEntry(component);
    return entry != nullptr && entry->presenter ? &entry->presenter->Statistics() : nullptr;
}

} // namespace rocks::ui
