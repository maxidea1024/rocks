#include "HlodConfig.h"
#include "HlodDebugDraw.h"
#include "HlodTrace.h"
#include "HlodWorld.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Rendering/RenderComponentReadiness.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

namespace rocks::detail {

namespace {

constexpr LogCategory LogHlod{"Hlod"};

} // namespace

HlodWorld::HlodWorld(Allocator& allocator, World& world, WorldStreamingSubsystem& streaming,
                     const RenderSceneSubsystem& scene) noexcept
    : allocator_(&allocator), world_(world), streaming_(streaming), scene_(scene),
      transition_(allocator, *this), levels_(allocator), actors_(allocator), actorCells_(allocator),
      shadowless_(allocator), hiddenSources_(allocator) {
}

HlodWorld::~HlodWorld() = default;

Result<void> HlodWorld::Attach() noexcept {
    if (auto attached = streaming_.SetCellHold(this); !attached) {
        return attached;
    }

    auto added = world_.AddLevelListener(&OnLevelChanged, this);
    if (added) {
        added = world_.AddLoadQuery(&IsLoadSettled, this);
    }

    if (!added) {
        Detach();
        return added;
    }

    RefreshConfig();
    return added;
}

void HlodWorld::Detach() noexcept {
    // 달지 못한 것을 떼면 NotFound이고 아무 일도 없다.
    (void)world_.RemoveLoadQuery(&IsLoadSettled, this);
    (void)world_.RemoveLevelListener(&OnLevelChanged, this);
    (void)streaming_.SetCellHold(nullptr);
    Clear();
}

void HlodWorld::SetClock(uint64 (*clock)(void* context) noexcept, void* context) noexcept {
    clock_ = clock;
    clockContext_ = context;
}

uint64 HlodWorld::Now() const noexcept {
    return clock_ != nullptr ? clock_(clockContext_) : platform::MonotonicNanoseconds();
}

void HlodWorld::Clear() noexcept {
    transition_.Clear();
    levels_.Clear();
    actors_.Clear();
    actorCells_.Clear();
    shadowless_.Clear();
    ShowSources();
    running_ = false;
    failed_ = false;
    unknownReported_ = false;
    ReportStats();
}

HlodStats HlodWorld::Stats() const noexcept {
    HlodStats stats;
    for (uint32 standIn = 0; standIn < actors_.Size(); ++standIn) {
        // 게임이 없앤 Actor는 세지 않는다.
        if (!world_.With<Actor>(actors_[standIn], [](Actor&) noexcept {})) {
            continue;
        }

        const HlodStandInState state = transition_.State(standIn);
        stats.hiddenActors += state == HlodStandInState::Hidden ? 1u : 0u;
        stats.preparingActors += state == HlodStandInState::Preparing ? 1u : 0u;
        stats.shownActors += state == HlodStandInState::Shown ? 1u : 0u;
    }

    const HlodTransitionStats& transition = transition_.Stats();
    stats.heldCells = transition_.HeldCells();
    stats.arrivalTimeouts = transition.arrivalTimeouts;
    stats.holdTimeouts = transition.holdTimeouts;
    stats.longestArrivalNanoseconds = transition.longestArrivalNanoseconds;
    stats.unknownActors = unknownActors_;
    return stats;
}

void HlodWorld::ReportStats() noexcept {
    const HlodStats stats = Stats();
    TraceHlodStats(reported_, stats);
    reported_ = stats;
    statsDirty_ = false;
}

void HlodWorld::RefreshConfig() noexcept {
    const HlodConfig config = ReadHlodConfig(world_);
    transition_.SetSettings(config.transition, Now());
    streaming_.SetHlodCellsEnabled(config.loadsCells && !failed_);
    SetDebugMode(config.debug);
    if (shadows_ != config.shadows) {
        shadows_ = config.shadows;
        if (shadows_) {
            TurnShadowsOn();
        } else {
            TurnAllShadowsOff();
        }
    }
}

void HlodWorld::OnStreamingStarted(World& world) noexcept {
    const Span<const StreamingCellInfo> cells = streaming_.Cells();
    auto started = transition_.Start(cells);
    if (started) {
        started = levels_.TryResize(cells.Size());
    }

    if (started) {
        started = actors_.TryResize(transition_.StandInCount());
    }

    if (started) {
        started = actorCells_.TryResize(transition_.StandInCount());
    }

    if (!started) {
        Clear();
        failed_ = true;
        Log::Error(LogHlod, "The far stand-ins of {World} are not shown: {Error}", world.Name(),
                   ErrorCodeName(started.Error()));
    }

    running_ = started.IsOk();
    RefreshConfig();
}

void HlodWorld::OnStreamingStopped(World& world) noexcept {
    (void)world;
    Clear();
    RefreshConfig();
}

bool HlodWorld::ShouldHold(World& world, uint32 cell) noexcept {
    (void)world;
    const bool holds = running_ && transition_.ShouldHold(cell);
    statsDirty_ = statsDirty_ || holds;
    return holds;
}

void HlodWorld::OnStreamingAdvanced(World& world) noexcept {
    RefreshConfig();
    if (running_) {
        const HlodTransitionStats before = transition_.Stats();
        transition_.Advance(Now(), world.IsPaused());
        const HlodTransitionStats& after = transition_.Stats();
        // 바뀔 대신이 없어도 센 것은 알린다.
        statsDirty_ = statsDirty_ || after.arrivalTimeouts != before.arrivalTimeouts ||
                      after.holdTimeouts != before.holdTimeouts ||
                      after.longestArrivalNanoseconds != before.longestArrivalNanoseconds;
        // 기다리는 셀이 있으면 그 수가 알림 없이 줄 수 있다.
        if (statsDirty_ || reported_.heldCells != 0) {
            ReportStats();
        }

        DrawDebug();
    }
}

void HlodWorld::OnLevelChanged(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept {
    HlodWorld& self = *static_cast<HlodWorld*>(owner);
    if (!self.running_ ||
        (change != LevelChange::AdoptionFinished && change != LevelChange::Removing)) {
        return;
    }

    const auto number = world.GetLevelStreamingCell(level);
    if (!number || number.Value() == NoStreamingCell ||
        static_cast<usize>(number.Value()) >= self.levels_.Size()) {
        return;
    }

    const uint32 cell = static_cast<uint32>(number.Value());
    if (change == LevelChange::Removing) {
        if (self.levels_[cell] == level) {
            self.RemoveCell(cell);
        }
    } else if (self.streaming_.CellLevel(cell) == level) {
        // 게임 코드가 직접 편입한 셀 Level은 다루지 않는다.
        self.AdoptCell(cell, level);
    }
}

void HlodWorld::AdoptCell(uint32 cell, ObjectHandle level) noexcept {
    levels_[cell] = level;
    statsDirty_ = true;
    const bool isStandIn = !streaming_.Cells()[cell].hlodSources.IsEmpty();
    const bool isReplaced = transition_.HasStandIns(cell);
    Array<ObjectHandle> components(*allocator_);
    if (isStandIn) {
        AttachActors(cell, level);
    }

    if (isReplaced) {
        Array<ObjectHandle> actors(*allocator_);
        auto collected = AppendActors(level, actors);

        // 보이기로 한 것만 기다린다. 숨은 대신은 준비하지 않는다.
        for (usize index = 0; collected && index < actors.Size(); ++index) {
            const auto hidden = world_.With<Actor>(
                actors[index], [](Actor& actor) noexcept { return actor.IsHidden(); });
            if (hidden && !hidden.Value()) {
                collected = AppendPrimitives(actors[index], components);
            }
        }

        if (!collected) {
            Log::Warning(LogHlod,
                         "Streaming cell {Cell} of {World} does not wait for everything it draws: "
                         "{Error}",
                         streaming_.Cells()[cell].name.View(), world_.Name(),
                         ErrorCodeName(collected.Error()));
        }
    }

    transition_.FinishAdoption(cell, Move(components), Now());
    if (debug_ == HlodDebugMode::StandInsOnly) {
        HideSources(cell);
    }
}

void HlodWorld::SetDebugMode(HlodDebugMode mode) noexcept {
    if (debug_ == mode) {
        return;
    }

    debug_ = mode;
    ShowSources();
    for (uint32 cell = 0; mode == HlodDebugMode::StandInsOnly && cell < levels_.Size(); ++cell) {
        HideSources(cell);
    }
}

void HlodWorld::HideSources(uint32 cell) noexcept {
    if (levels_[cell].IsNull() || !transition_.HasStandIns(cell) ||
        !streaming_.Cells()[cell].hlodSources.IsEmpty()) {
        return;
    }

    Array<ObjectHandle> actors(*allocator_);
    Array<ObjectHandle> components(*allocator_);
    // 디버그 보기라, 적지 못한 것은 그대로 보인다.
    (void)AppendActors(levels_[cell], actors);
    for (const ObjectHandle actor : actors) {
        (void)AppendPrimitives(actor, components);
    }

    for (const ObjectHandle component : components) {
        if (hiddenSources_.TryPushBack(CellComponent{cell, component})) {
            (void)world_.With<PrimitiveComponent>(
                component,
                [](PrimitiveComponent& value) noexcept { value.SetRenderStandby(true); });
        }
    }
}

void HlodWorld::ShowSources() noexcept {
    for (const CellComponent& hidden : hiddenSources_) {
        (void)world_.With<PrimitiveComponent>(
            hidden.component,
            [](PrimitiveComponent& value) noexcept { value.SetRenderStandby(false); });
    }

    hiddenSources_.Clear();
}

void HlodWorld::DrawDebug() const noexcept {
    if (debug_ != HlodDebugMode::Boxes) {
        return;
    }

    for (uint32 standIn = 0; standIn < actors_.Size(); ++standIn) {
        (void)world_.With<Actor>(actors_[standIn], [&](Actor& actor) noexcept {
            for (const ObjectHandle component : actor.Components()) {
                (void)world_.With<PrimitiveComponent>(
                    component, [&](PrimitiveComponent& value) noexcept {
                        DrawHlodStandIn(world_, value, transition_.State(standIn));
                    });
            }
        });
    }

    const Span<const StreamingCellInfo> cells = streaming_.Cells();
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        if (streaming_.IsCellHeld(cell)) {
            DrawHeldCell(world_, cells[cell].contentBounds);
        }
    }
}

void HlodWorld::RemoveCell(uint32 cell) noexcept {
    levels_[cell] = {};
    statsDirty_ = true;
    for (uint32 standIn = 0; standIn < actors_.Size(); ++standIn) {
        if (!actors_[standIn].IsNull() && actorCells_[standIn] == cell) {
            actors_[standIn] = {};
        }
    }

    RemoveComponentsOf(cell, shadowless_);
    RemoveComponentsOf(cell, hiddenSources_);
    transition_.RemoveCell(cell, Now());
}

void HlodWorld::RemoveComponentsOf(uint32 cell, Array<CellComponent>& components) noexcept {
    for (usize index = 0; index < components.Size();) {
        if (components[index].cell == cell) {
            (void)components.TryRemoveAtSwap(index);
        } else {
            ++index;
        }
    }
}

void HlodWorld::AttachActors(uint32 cell, ObjectHandle level) noexcept {
    // 목록을 베끼지 않는다. 할당에 실패해 대신을 잇지 못하면 소스가 내려간 땅이 빈다.
    (void)world_.With<Level>(level, [&](Level& value) noexcept {
        for (const ObjectHandle actor : value.Actors()) {
            AttachActor(cell, actor);
        }

        for (const ObjectHandle actor : value.SpawnedActors()) {
            AttachActor(cell, actor);
        }
    });
}

void HlodWorld::AttachActor(uint32 cell, ObjectHandle actor) noexcept {
    const auto entity = world_.With<HlodActor>(
        actor, [](HlodActor& value) noexcept { return value.GetEntityGuid(); });
    if (!entity) {
        return;
    }

    const uint32 standIn = transition_.FindStandIn(cell, entity.Value());
    if (standIn == HlodTransition::NoStandIn || !actors_[standIn].IsNull()) {
        (void)world_.With<Actor>(
            actor, [](Actor& value) noexcept { return value.SetActorHiddenInGame(true); });
        ++unknownActors_;
        statsDirty_ = true;
        if (!unknownReported_) {
            unknownReported_ = true;
            Log::Error(LogHlod,
                       "Streaming cell {Cell} of {World} has an HLOD actor that the map does not "
                       "know; it stays hidden. Cook the map again",
                       streaming_.Cells()[cell].name.View(), world_.Name());
        }

        return;
    }

    actors_[standIn] = actor;
    actorCells_[standIn] = cell;
    // 저장한 값과 무관하게 판정의 첫 상태(Hidden)에서 시작한다.
    ApplyStandIn(standIn, HlodStandInState::Hidden);
    if (!shadows_) {
        TurnShadowsOff(cell, actor);
    }

    transition_.AttachStandIn(standIn, Now());
}

Result<void> HlodWorld::AppendActors(ObjectHandle level, Array<ObjectHandle>& out) const noexcept {
    return world_.With<Level>(level, [&out](Level& value) noexcept {
        // 배치된 prefab을 펼친 Actor는 따로 든다.
        if (auto added = out.TryAppend(value.Actors()); !added) {
            return added;
        }

        return out.TryAppend(value.SpawnedActors());
    });
}

Result<void> HlodWorld::AppendPrimitives(ObjectHandle actor,
                                         Array<ObjectHandle>& out) const noexcept {
    return world_.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (!world_.With<PrimitiveComponent>(component, [](PrimitiveComponent&) noexcept {})) {
                continue;
            }

            if (auto added = out.TryPushBack(component); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

bool HlodWorld::IsCellAllowed(uint32 cell) const noexcept {
    return streaming_.CellLayerTarget(cell) == StreamingCellTarget::Activated;
}

bool HlodWorld::IsCellWanted(uint32 cell) const noexcept {
    return streaming_.CellTarget(cell) == StreamingCellTarget::Activated;
}

bool HlodWorld::HasCellFailed(uint32 cell) const noexcept {
    return streaming_.CellState(cell) == StreamingCellState::Failed;
}

bool HlodWorld::IsComponentReady(ObjectHandle component) const noexcept {
    const auto ready = world_.With<PrimitiveComponent>(
        component, [this](const PrimitiveComponent& value) noexcept {
            return scene_.ComponentReadiness(value).IsSettled();
        });
    // 사라진 것은 기다려도 오지 않는다.
    return !ready || ready.Value();
}

bool HlodWorld::IsStandInReady(uint32 standIn) const noexcept {
    const auto ready = world_.With<Actor>(actors_[standIn], [this](Actor& actor) noexcept {
        for (const ObjectHandle component : actor.Components()) {
            if (!IsComponentReady(component)) {
                return false;
            }
        }

        return true;
    });
    return !ready || ready.Value();
}

void HlodWorld::ApplyStandIn(uint32 standIn, HlodStandInState state) noexcept {
    statsDirty_ = true;
    // 게임이 Actor를 없앴으면 할 일이 없다.
    (void)world_.With<Actor>(actors_[standIn], [&](Actor& actor) noexcept {
        const bool prepares = state == HlodStandInState::Preparing;
        for (const ObjectHandle component : actor.Components()) {
            (void)world_.With<PrimitiveComponent>(component,
                                                  [prepares](PrimitiveComponent& value) noexcept {
                                                      value.SetRenderStandby(prepares);
                                                  });
        }

        return actor.SetActorHiddenInGame(state == HlodStandInState::Hidden);
    });
}

void HlodWorld::TurnShadowsOff(uint32 cell, ObjectHandle actor) noexcept {
    (void)world_.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            (void)world_.With<PrimitiveComponent>(
                component, [&](PrimitiveComponent& primitive) noexcept {
                    // 적지 못하면 되돌릴 수 없으므로 그대로 둔다.
                    if (primitive.CastsShadow() &&
                        shadowless_.TryPushBack(CellComponent{cell, component})) {
                        primitive.SetCastShadow(false);
                    }
                });
        }
    });
}

void HlodWorld::TurnAllShadowsOff() noexcept {
    for (uint32 standIn = 0; standIn < actors_.Size(); ++standIn) {
        if (!actors_[standIn].IsNull()) {
            TurnShadowsOff(actorCells_[standIn], actors_[standIn]);
        }
    }
}

void HlodWorld::TurnShadowsOn() noexcept {
    for (const CellComponent& turned : shadowless_) {
        (void)world_.With<PrimitiveComponent>(
            turned.component,
            [](PrimitiveComponent& primitive) noexcept { primitive.SetCastShadow(true); });
    }

    shadowless_.Clear();
}

bool HlodWorld::IsLoadSettled(void* owner, World& world, StringBuilderBase* waiting) noexcept {
    (void)world;
    const HlodWorld& self = *static_cast<const HlodWorld*>(owner);
    if (!self.running_ || self.transition_.IsSettled(self.Now())) {
        return true;
    }

    if (waiting != nullptr) {
        (void)waiting->TryAppend("the far stand-ins of streaming cells");
    }

    return false;
}

} // namespace rocks::detail
