#include <UiWorld/WorldWidgetSubsystem.h>

#include "WorldWidgetCVars.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <UiWidget/Binding/WidgetEventCatalog.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTemplateLoad.h>
#include <UiRender/LaneUiRenderer.h>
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
    // 준비하는 위젯 에셋과 그 준비다(없으면 준비 중이 아니다).
    AssetId design{};
    UniquePtr<WidgetTemplateLoad> loading;
    // 준비를 시작하거나 위젯이 바뀐 횟수다.
    uint32 changes = 0;
    // 앞 그리기의 시계 값(초)이다(그 시계는 timing).
    double lastDraw = 0.0;
    // 위젯 창에 준 누적 시각이다. 시계를 바꿔도 줄지 않는다.
    double windowTime = 0.0;
    // 마지막으로 화면에 들어온 실제 시각이다.
    double lastSeen = 0.0;
    // lastDraw가 뜻이 있는지다(크기가 0이라 그리지 못한 프레임도 시각은 잰다).
    bool timed = false;
    WidgetTimingPolicy timing = WidgetTimingPolicy::RealTime;
    bool drawn = false;
    bool seen = false;
    bool failing = false;
    bool removed = false;
};

// World의 위젯 에셋을 읽는 길이다. 컴포넌트들이 template 캐시를 함께 쓴다.
struct WorldWidgetSubsystem::Designs {
    Designs(AssetManager& assets, Allocator& allocator, WidgetEventCatalog&& standard,
            const WidgetEventCatalog* given) noexcept
        : manager(assets), source(assets), standardEvents(Move(standard)),
          events(given != nullptr ? *given : standardEvents), library(source, allocator, &events) {
    }

    AssetManager& manager;
    AssetManagerWidgetAssetSource source;
    WidgetEventCatalog standardEvents;
    const WidgetEventCatalog& events;
    WidgetTemplateLibrary library;
};

WorldWidgetSubsystem::WorldWidgetSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), views_(allocator), pointers_(allocator),
      focuses_(allocator) {
}

WorldWidgetSubsystem::~WorldWidgetSubsystem() noexcept = default;

WorldSubsystemType WorldWidgetSubsystem::Type() noexcept {
    static const SubsystemKey after[] = {SubsystemKeyOf<ComponentAssetLoader>()};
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
    type.optionalDependencies = Span<const SubsystemKey>(after, 1);
    return type;
}

Result<void> WorldWidgetSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void WorldWidgetSubsystem::Deinitialize(World&) noexcept {
    DetachViewport();
    entries_.Clear();
    designs_.Reset();
    views_.Clear();
    observerView_.Reset();
    screenDrawer_ = nullptr;
    renderer_ = nullptr;
    laneRenderer_ = nullptr;
    world_ = nullptr;
}

Result<void> WorldWidgetSubsystem::AttachRenderer(LaneUiRenderer& renderer) noexcept {
    auto attached = AttachRenderer(static_cast<UiRenderer&>(renderer));
    if (attached) {
        laneRenderer_ = &renderer;
    }

    return attached;
}

Result<void> WorldWidgetSubsystem::AttachRenderer(UiRenderer& renderer) noexcept {
    if (renderer_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    renderer_ = &renderer;
    return Result<void>::Success();
}

void WorldWidgetSubsystem::DetachRenderer() noexcept {
    if (world_ == nullptr) {
        return;
    }

    ObjectAccessScope scope(world_->Access());
    for (auto& entry : entries_) {
        auto component = world_->Objects().ResolveForWrite<WorldWidgetComponent>(world_->Access(),
                                                                                 entry->component);
        if (component) {
            component.Value().Get().Value()->HideSurface();
        }

        entry->presenter.Reset();
        // 새 렌더러에서는 처음부터 다시 그린다.
        entry->drawn = false;
        entry->timed = false;
    }

    renderer_ = nullptr;
    laneRenderer_ = nullptr;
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

Result<void> WorldWidgetSubsystem::SetObserverView(const WorldWidgetPlayerView& view) noexcept {
    if (!view.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    observerView_ = view;
    return Result<void>::Success();
}

void WorldWidgetSubsystem::ClearObserverView() noexcept {
    observerView_.Reset();
}

const WorldWidgetPlayerView* WorldWidgetSubsystem::PlayerView(uint32 playerId) const noexcept {
    for (const auto& slot : views_) {
        if (slot.playerId == playerId) {
            return &slot.view;
        }
    }

    return nullptr;
}

Result<void> WorldWidgetSubsystem::SetScreenDrawer(PlayerScreenDrawer* drawer) noexcept {
    if (drawer != nullptr && screenDrawer_ != nullptr && screenDrawer_ != drawer) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    screenDrawer_ = drawer;
    return Result<void>::Success();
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

Result<void> WorldWidgetSubsystem::SetEventCatalog(const WidgetEventCatalog& catalog) noexcept {
    if (designs_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    events_ = &catalog;
    return Result<void>::Success();
}

Result<WorldWidgetSubsystem::Designs*> WorldWidgetSubsystem::EnsureDesigns() noexcept {
    if (designs_) {
        return Result<Designs*>::Success(designs_.Get());
    }

    // 시험·도구는 World를 만든 뒤 loader에 manager를 묶으므로 쓸 때 찾는다.
    auto* loader = world_ != nullptr ? world_->GetSubsystem<ComponentAssetLoader>() : nullptr;
    if (loader == nullptr || loader->Manager() == nullptr) {
        return Result<Designs*>::Failure(ErrorCode::Unsupported);
    }

    auto standard = events_ != nullptr
                        ? Result<WidgetEventCatalog>::Success(WidgetEventCatalog(allocator_))
                        : WidgetEventCatalog::CreateStandard(allocator_);
    if (!standard) {
        return Result<Designs*>::Failure(standard.Error());
    }

    auto made = UniquePtr<Designs>::TryMake(allocator_, *loader->Manager(), allocator_,
                                            Move(standard.Value()), events_);
    if (!made) {
        return Result<Designs*>::Failure(made.Error());
    }

    designs_ = Move(made.Value());
    return Result<Designs*>::Success(designs_.Get());
}

Result<void> WorldWidgetSubsystem::RequestWidget(ObjectHandle component, AssetId asset) noexcept {
    Entry* entry = FindEntry(component);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ++entry->changes;
    entry->loading.Reset();
    auto designs = EnsureDesigns();
    if (!designs) {
        return Result<void>::Failure(designs.Error());
    }

    auto made = UniquePtr<WidgetTemplateLoad>::TryMake(allocator_, designs.Value()->library,
                                                       designs.Value()->manager);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started = made.Value()->Start(asset); !started) {
        return started;
    }

    entry->design = asset;
    entry->loading = Move(made.Value());
    return Result<void>::Success();
}

void WorldWidgetSubsystem::OnWidgetChanged(ObjectHandle component) noexcept {
    if (Entry* entry = FindEntry(component)) {
        ++entry->changes;
        entry->loading.Reset();
        // 앞 위젯의 그림을 내지 않고, 간격과 화면 밖을 묻지 않고 새 위젯을 그린다.
        entry->drawn = false;
        entry->timed = false;
    }
}

void WorldWidgetSubsystem::ReleaseElements() noexcept {
    // 해체 통지가 목록을 바꿀 수 있다. 지워진 컴포넌트는 스스로 놓는다.
    ObjectAccessScope scope(world_->Access());
    for (usize index = entries_.Size(); index > 0; --index) {
        if (index <= entries_.Size()) {
            (void)world_->With<WorldWidgetComponent>(entries_[index - 1]->component,
                                                     [](WorldWidgetComponent& widget) noexcept {
                                                         widget.ReleaseElements();
                                                         return Result<void>::Success();
                                                     });
        }
    }
}

bool WorldWidgetSubsystem::IsPreparingWidget(ObjectHandle component) const noexcept {
    const Entry* entry = FindEntry(component);
    return entry != nullptr && entry->loading;
}

bool WorldWidgetSubsystem::IsTickable() const noexcept {
    return true;
}

bool WorldWidgetSubsystem::TickWhenPaused() const noexcept {
    return true;
}

void WorldWidgetSubsystem::OnTick(World&, const TickContext&) noexcept {
    // 위젯을 만드는 동안 게임 코드가 목록을 바꿀 수 있다. 뒤에 더해진 항목은 다음 프레임이 본다.
    for (usize index = entries_.Size(); index > 0; --index) {
        if (index > entries_.Size()) {
            continue;
        }

        Entry& entry = *entries_[index - 1];
        if (entry.removed || !entry.loading) {
            continue;
        }

        // 이 프레임 끝에 지워질 컴포넌트에는 만들지 않는다.
        if (world_->IsPendingDestroy(entry.component)) {
            entry.loading.Reset();
            continue;
        }

        WidgetCompileDiagnostic why(allocator_);
        auto done = entry.loading->Poll(&why);
        if (!done) {
            continue;
        }

        const ObjectHandle component = entry.component;
        const AssetId asset = entry.design;
        entry.loading.Reset();
        const auto shown =
            *done ? InstallWidget(component, *done->Value()) : Result<void>::Failure(done->Error());
        if (!shown) {
            Log::Error(LogWorldWidgetSubsystem,
                       "World widget component #{Slot} could not use the widget asset {Asset}: "
                       "{Error} ({Code})",
                       component.slot, asset, ErrorCodeName(shown.Error()),
                       WidgetCompileDiagnosticName(why.code));
        }
    }
}

Result<void> WorldWidgetSubsystem::InstallWidget(ObjectHandle component,
                                                 const WidgetTemplate& design) noexcept {
    auto& objects = world_->Objects();
    ObjectAccessScope scope(world_->Access());
    const uint32 changes = FindEntry(component)->changes;
    auto made = design.Instantiate(objects, {}, {}, design.CompiledEventCatalog());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    {
        auto created = objects.ResolveForWrite<UserWidget>(world_->Access(), made.Value().Handle());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        if (auto ready = created.Value().Get().Value()->Initialize(objects); !ready) {
            return ready;
        }
    }

    const Entry* entry = FindEntry(component);
    if (entry == nullptr || entry->changes != changes) {
        return Result<void>::Success();
    }

    return world_->With<WorldWidgetComponent>(component,
                                              [&](WorldWidgetComponent& widget) noexcept {
                                                  return widget.SetWidget(made.Value().Handle());
                                              });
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
        // 위젯 코드가 화면을 뗐으면 그 화면에 더 놓지 않는다.
        if (viewport_ != &viewport) {
            break;
        }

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
    viewport_ = nullptr;
    ReleasePlayers();
    // 떼는 동안 위젯 코드가 컴포넌트를 만들거나 지울 수 있다. 지운 것은 표시만 하고 끝에 거둔다.
    const bool nested = visiting_;
    visiting_ = true;
    ROCKS_ON_SCOPE_EXIT {
        visiting_ = nested;
        if (!nested) {
            SweepRemoved();
        }
    };
    ObjectAccessScope scope(world_->Access());
    for (usize index = 0; index < entries_.Size(); ++index) {
        auto component = world_->Objects().ResolveForWrite<WorldWidgetComponent>(
            world_->Access(), entries_[index]->component);
        if (component) {
            component.Value().Get().Value()->RemoveFromScreen();
        }
    }
}

void WorldWidgetSubsystem::ReleasePlayers() noexcept {
    ++releaseCount_;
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
        const uint32 releases = releaseCount_;
        AimPointer(slot);
        if (releases != releaseCount_) {
            slot.pointer.Reset(*world_, slot.user);
            return;
        }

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
        QueryParams params;
        // 장면 물체는 보이는 모양대로 가린다(UE GetHitResultAtScreenPosition bTraceComplex).
        params.traceComplex = true;
        // 자기 화면 밖(나눈 화면의 옆 칸, 끌어서 나간 곳)에서는 새로 가리키지 않는다.
        const Vec2 inside = slot.position - view->rectMin;
        const bool onScreen = inside.x >= 0 && inside.y >= 0 && inside.x < view->rectSize.x &&
                              inside.y < view->rectSize.y;
        // 가까운 것 하나만 본다. 장면 물체가 가리면 위젯은 받지 않는다.
        if (onScreen &&
            LineTraceFirst(*world_, origin, origin + direction * WorldWidgetPointerReach,
                           QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit)) {
            auto component =
                world_->Objects().Resolve<WorldWidgetComponent>(world_->Access(), hit.component);
            if (component) {
                const auto& widget = *component.Value().Get().Value();
                const Vec3d forward = widget.WorldMatrix().TransformVector({1, 0, 0});
                const bool front = Dot(forward, direction) < 0;
                const bool running =
                    !world_->IsFramePaused() || widget.GetTickSettings().tickWhenPaused;
                if (front && running && !widget.IsScreenSpace() && widget.ReceivesHardwareInput() &&
                    widget.IsWidgetActive() && widget.IsVisible() && !widget.GetWidget().IsNull()) {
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
    const uint32 releases = releaseCount_;
    AimPointer(slot);
    if (releases != releaseCount_) {
        // hover를 잃은 위젯의 처리기가 플레이어를 놓았다. 이 사건을 받을 곳이 없다.
        pointer.Reset(*world_, user);
        return Result<bool>::Success(false);
    }

    auto routed = Result<bool>::Success(false);
    if (event.type == PointerEventType::Down) {
        auto held = EnsureFocus(player, user);
        if (!held) {
            return Result<bool>::Failure(held.Error());
        }

        WorldWidgetFocus focus = held.Value()->focus;
        const uint32 clears = focusClearCount_;
        if (pointer.Hovered().IsNull() && !pointer.HasCapture(*world_, user)) {
            // 위젯이 아닌 곳을 눌렀다. 다른 단추로 끌고 있는 중이면 그 위젯이 받는다.
            focus.MoveTo(*world_, user, {});
        } else {
            routed = pointer.Press(*world_, user, focus, event.button, event.clickCount);
        }

        if (releases != releaseCount_ || clears != focusClearCount_) {
            // 처리기가 focus를 지웠다. 그 뒤에 얻은 focus도 놓는다.
            focus.MoveTo(*world_, user, {});
        }

        for (auto& entry : focuses_) {
            if (entry.player == player && entry.user == user) {
                entry.focus = focus;
            }
        }
    } else {
        routed = pointer.Route(*world_, user, event);
    }

    if (releases != releaseCount_) {
        // 처리기가 플레이어를 놓았다. 목록에 칸이 없으므로 여기서 누름을 취소한다.
        pointer.Reset(*world_, user);
        return routed;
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
    ++focusClearCount_;
    ObjectAccessScope scope(world_->Access());
    for (auto& slot : focuses_) {
        if (slot.player == player) {
            // focus 잃음 처리기가 목록을 바꿀 수 있어 사본으로 옮긴다.
            WorldWidgetFocus focus = slot.focus;
            slot.focus.Forget();
            focus.MoveTo(*world_, user, {});
            return;
        }
    }
}

Result<void> WorldWidgetSubsystem::NoteGamepad(uint32 player, uint32 user,
                                               const input::InputEvent& event) noexcept {
    auto held = EnsureFocus(player, user);
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    held.Value()->focus.NoteGamepad(event);
    return Result<void>::Success();
}

bool WorldWidgetSubsystem::IsOnAnyScreen(const WorldWidgetComponent& component) const noexcept {
    for (const auto& slot : views_) {
        if (slot.view.MightSee(component.Bounds())) {
            return true;
        }
    }

    return observerView_.HasValue() && observerView_->MightSee(component.Bounds());
}

bool WorldWidgetSubsystem::ShouldDraw(Entry& entry,
                                      const WorldWidgetComponent& component) const noexcept {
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
    // 처음 그리거나 숨었던 면을 다시 보이는 것이면 간격·수동·화면 밖을 묻지 않는다(다시 부탁하기를
    // 기다리면 그동안 장면에 없다).
    const bool fresh = !entry.drawn || (laneRenderer_ != nullptr && !component.IsSurfaceShown());
    // 렌더 lane이 버렸거나 호스트가 넘기지 못한 타깃은 비었거나 낡았다.
    const bool stale = entry.drawn && entry.presenter && entry.presenter->NeedsRedraw();
    // 배경색은 타깃을 지우는 색이라 다시 그려야 보인다.
    const bool recolored = entry.drawn && entry.presenter &&
                           !(entry.presenter->ClearColor() == component.SurfaceClearColor());
    return component.IsWidgetActive() && component.IsVisible() && !component.GetWidget().IsNull() &&
           (fresh || stale || recolored ||
            ((recent || component.TicksWhenOffscreen()) && now - entry.lastDraw >= interval &&
             (!component.IsManualRedraw() || component.IsRedrawRequested())));
}

Result<bool> WorldWidgetSubsystem::DrawEntry(Entry& entry, WorldWidgetComponent& component,
                                             uint64 frame, UiDrawBuffer& buffer) noexcept {
    if (!entry.presenter) {
        auto made = UniquePtr<WorldWidgetPresenter>::TryMake(allocator_, allocator_, *renderer_);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        entry.presenter = Move(made.Value());
    }

    const GameClock& clock = world_->Clock();
    const double now = entry.timing == WidgetTimingPolicy::GameTime ? clock.GameTimeSeconds()
                                                                    : clock.UnscaledTimeSeconds();
    const double delta = entry.timed && now > entry.lastDraw ? now - entry.lastDraw : 0.0;
    const usize before = buffer.PendingPassCount();
    const uint32 changes = entry.changes;
    // 그리는 동안 다시 부탁하면 다음 프레임에 그린다.
    component.TakeRedrawRequest();
    auto prepared =
        entry.presenter->Prepare(component, frame, {entry.windowTime + delta, delta}, buffer);
    if (!prepared) {
        buffer.DiscardPending(before);
        component.RequestRedraw();
        // 크기를 바꾼 뒤 실패했으면 보이던 타깃은 이미 놓였다.
        if (laneRenderer_ != nullptr &&
            !(laneRenderer_->HandleOf(entry.presenter->Resource()).slot ==
              component.SurfaceTexture().slot)) {
            component.HideSurface();
            entry.drawn = false;
        }

        return prepared;
    }

    entry.windowTime += delta;
    // 그리는 동안 위젯이 바뀌었으면 새 위젯은 아직 그리지 않은 것이다.
    if (entry.changes != changes) {
        return prepared;
    }

    entry.lastDraw = now;
    entry.timed = true;
    const Vec2 size = component.CurrentDrawSize();
    if (size.x <= 0 || size.y <= 0) {
        // 원하는 크기가 아직 0이라 그린 것이 없다. 부탁을 남겨 크기가 생기면 그린다.
        component.HideSurface();
        component.RequestRedraw();
        return prepared;
    }

    if (auto shown = ShowEntry(entry, component); !shown) {
        // 다음 프레임에 다시 보인다.
        entry.drawn = false;
        component.RequestRedraw();
        return Result<bool>::Failure(shown.Error());
    }

    entry.drawn = true;
    return prepared;
}

Result<void> WorldWidgetSubsystem::ShowEntry(const Entry& entry,
                                             WorldWidgetComponent& component) noexcept {
    if (laneRenderer_ == nullptr) {
        return Result<void>::Success();
    }

    const Vec2 size = component.CurrentDrawSize();
    return component.ShowSurface(
        render::RenderTextureRef{laneRenderer_->HandleOf(entry.presenter->Resource()).slot},
        render::RenderTextureExtent{static_cast<uint32>(size.x), static_cast<uint32>(size.y), 1});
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
        // 다시 월드 공간이 되거나 켜지면 바로 그려 장면에 보인다. 파괴를 기다리는 것은 곧
        // 사라지므로 그리지 않는다.
        if (component.IsScreenSpace() || !component.IsWidgetActive() ||
            world_->IsPendingDestroy(handle)) {
            component.HideSurface();
            entry->drawn = false;
            if (entry->presenter) {
                entry->presenter->SkipFrame();
            }

            continue;
        }

        component.ReleaseReplacedMaterials();
        if (!ShouldDraw(*entry, component)) {
            if (entry->presenter) {
                entry->presenter->SkipFrame();
            }

            continue;
        }

        auto result = DrawEntry(*entry, component, frame, buffer);
        NoteOutcome(handle, result ? ErrorCode::None : result.Error(), "drawn");
        drawn += result && result.Value() ? 1 : 0;
    }

    return Result<uint32>::Success(drawn);
}

void WorldWidgetSubsystem::InvalidateSurfaces() noexcept {
    for (const auto& entry : entries_) {
        if (entry->presenter) {
            entry->presenter->Invalidate();
        }
    }
}

void WorldWidgetSubsystem::InvalidateTextShaping() noexcept {
    if (world_ == nullptr) {
        return;
    }

    ObjectAccessScope scope(world_->Access());
    for (usize index = entries_.Size(); index > 0; --index) {
        if (index <= entries_.Size()) {
            (void)world_->With<WorldWidgetComponent>(
                entries_[index - 1]->component, [](WorldWidgetComponent& widget) noexcept {
                    widget.WindowApplication().InvalidateTextShaping();
                    return Result<void>::Success();
                });
        }
    }

    InvalidateSurfaces();
}

void WorldWidgetSubsystem::AdvanceTextureContentSeen(uint64 beforeUpload) noexcept {
    for (const auto& entry : entries_) {
        if (entry->presenter) {
            entry->presenter->AdvanceTextureContentSeen(beforeUpload);
        }
    }
}

UiTextureId WorldWidgetSubsystem::Resource(ObjectHandle component) const noexcept {
    const Entry* entry = FindEntry(component);
    return entry != nullptr && entry->presenter && entry->drawn ? entry->presenter->Resource()
                                                                : UiTextureId{};
}

const UiFrameStatistics* WorldWidgetSubsystem::Statistics(ObjectHandle component) const noexcept {
    const Entry* entry = FindEntry(component);
    return entry != nullptr && entry->presenter ? &entry->presenter->Statistics() : nullptr;
}

} // namespace rocks::ui
