#include <UiWorld/WorldWidgetSubsystem.h>

#include "WorldWidgetCVars.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/WorldWidgetComponent.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ui::WorldWidgetSubsystem)

namespace rocks::ui {

namespace {

constexpr LogCategory LogWorldWidgetSubsystem{"UiWorld.WorldWidget"};

// 마지막으로 화면에 들어온 뒤 이 시간이 지나면 화면 밖으로 본다(UE ShouldDrawWidget
// RenderTimeThreshold 0.5초).
constexpr double WorldWidgetOffscreenSeconds = 0.5;
constexpr double WorldWidgetMillisecondsPerSecond = 1000.0;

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
    : allocator_(allocator), entries_(allocator), views_(allocator) {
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

Result<uint32> WorldWidgetSubsystem::PlaceScreenWidgets(GameViewportUi& viewport) noexcept {
    if (world_ == nullptr || visiting_) {
        return Result<uint32>::Failure(world_ == nullptr ? ErrorCode::NotReady : ErrorCode::Busy);
    }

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

    return Result<uint32>::Success(placed);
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
