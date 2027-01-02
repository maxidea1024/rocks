#include <WorldSave/WorldSaveSubsystem.h>

#include "ActorCapture.h"
#include "ChildActorTracker.h"
#include "LevelActorTracker.h"
#include "PendingWorldRestore.h"
#include "SavedWorldFormat.h"
#include "SpawnedActorKeeper.h"
#include "WorldSaveClientGuard.h"
#include "WorldSaveLog.h"

#include <WorldSave/WorldSaveEngineSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::WorldSaveSubsystem)

namespace rocks {

using namespace world_save;

struct WorldSaveSubsystem::State {
    explicit State(Allocator& allocator) noexcept
        : saved(allocator), tracker(allocator, saved), spawned(allocator, saved),
          children(allocator, saved) {
    }

    SavedWorld saved;
    LevelActorTracker tracker;
    SpawnedActorKeeper spawned;
    ChildActorTracker children;
    // 게임이 파괴를 요청했지만 아직 World에 있는 Actor를 지운 것으로 적는다. 담기 전에 부른다.
    Result<void> SettleDestroys(World& world) noexcept;
    // 다시 올 수 없는 부모의 자식 기록을 버린다. leavingLevel은 내려가는 레벨이다.
    Result<void> DropRootlessChildren(World& world, ObjectHandle leavingLevel) noexcept {
        return spawned.IsRespawning()
                   ? Result<void>::Success()
                   : children.DropRootless(world, leavingLevel, spawned.Leaving());
    }

    // 게임이 파괴한 레벨의 Actor다. 여러 번 불러도 같다. onClients는 SavedWorld::removed의 값이다.
    void AddRemoved(const Guid& entity, bool onClients) noexcept;

    // 불러온 저장이다. 주 레벨이 올라오면 놓는다.
    UniquePtr<PendingWorldRestore> pending;
    // pending을 준 곳이다.
    WorldSaveEngineSubsystem* source = nullptr;
    // 주 레벨이 한 번이라도 올라왔다. 그 뒤에는 불러온 저장을 받지 않는다.
    bool opened = false;
};

Result<void> WorldSaveSubsystem::State::SettleDestroys(World& world) noexcept {
    Array<ObjectHandle> leaving(saved.spawned.GetAllocator());
    if (auto collected = world.CollectRequestedDestroys(leaving); !collected) {
        return collected;
    }

    for (const ObjectHandle actor : leaving) {
        if (world.IsActorFromLevel(actor)) {
            AddRemoved(world.GetEntityId(actor), world.TellsClientsOfDestroy(actor));
        }
    }

    return spawned.SetLeaving(leaving.View());
}

void WorldSaveSubsystem::State::AddRemoved(const Guid& entity, bool onClients) noexcept {
    tracker.Forget(entity);
    saved.actors.Erase(entity);
    saved.children.EraseUnder(entity);
    if (bool* known = saved.removed.Find(entity); known != nullptr) {
        *known = *known || onClients;
        return;
    }

    if (auto added = saved.removed.Insert(entity, onClients); !added) {
        Log::Error(LogWorldSave,
                   "The destruction of actor {Entity} could not be kept, so it comes back with its "
                   "level: {Error}",
                   entity, ErrorCodeName(added.Error()));
    }
}

WorldSaveSubsystem::WorldSaveSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

WorldSaveSubsystem::~WorldSaveSubsystem() = default;

WorldSubsystemType WorldSaveSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<WorldSaveSubsystem>();
    type.name = "WorldSave";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<WorldSaveSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    // 클라이언트의 상태는 서버가 보낸다.
    type.shouldCreate = [](const void* owner) noexcept {
        return WorldSubsystemGameOnly(owner) && static_cast<const World*>(owner)->HasAuthority();
    };
    return type;
}

WorldSubsystemType WorldSaveSubsystem::ClientGuardType() noexcept {
    return WorldSaveClientGuard::Type();
}

Result<void> WorldSaveSubsystem::Initialize(World& world) noexcept {
    auto state = UniquePtr<State>::TryMake(allocator_, allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    if (auto listening = world.AddLevelListener(&OnLevelChange, this); !listening) {
        return listening;
    }

    if (auto set = world.SetSaveSource(this); !set) {
        (void)world.RemoveLevelListener(&OnLevelChange, this);
        return set;
    }

    return Result<void>::Success();
}

void WorldSaveSubsystem::Deinitialize(World& world) noexcept {
    if (world.GetSaveSource() == this) {
        (void)world.SetSaveSource(nullptr);
    }

    (void)world.RemoveLevelListener(&OnLevelChange, this);
    // 맵을 열지 못하고 끝난 World다. 다음 World가 받게 한다.
    if (state_ && state_->pending) {
        state_->source->GiveBack(Move(state_->pending));
    }

    state_.Reset();
}

bool WorldSaveSubsystem::IsActorRemoved(const Guid& entity) const noexcept {
    return state_ && state_->saved.removed.Contains(entity);
}

usize WorldSaveSubsystem::SavedActorCount() const noexcept {
    return state_ ? state_->saved.actors.Count() : 0;
}

usize WorldSaveSubsystem::SavedSpawnCount() const noexcept {
    return state_ ? state_->saved.spawned.Size() : 0;
}

usize WorldSaveSubsystem::SavedChildCount() const noexcept {
    return state_ ? state_->saved.children.Count() : 0;
}

Result<void> WorldSaveSubsystem::Capture(World& world, SaveData& data) noexcept {
    // 끝나는 World에서는 게임이 만든 Actor가 이미 빠져 있다. 담으면 저장에서 사라진다.
    if (!state_ || world.HasEndedPlay()) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    auto map = world.MainLevel().IsNull() ? Result<AssetId>::Success(AssetId{})
                                          : world.GetLevelAsset(world.MainLevel());
    if (!map || map.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto settled = state_->SettleDestroys(world); !settled) {
        return settled;
    }

    if (auto captured = state_->tracker.CaptureAll(world); !captured) {
        return captured;
    }

    if (auto dropped = state_->DropRootlessChildren(world, ObjectHandle{}); !dropped) {
        return dropped;
    }

    if (auto captured = state_->children.CaptureAll(world, state_->spawned.Leaving()); !captured) {
        return captured;
    }

    Array<SavedSpawn> live(allocator_);
    if (auto captured = state_->spawned.CaptureLive(world, live); !captured) {
        return captured;
    }

    Array<uint8> bytes(allocator_);
    if (auto written = WriteSavedWorld(allocator_, state_->saved, live.View(), bytes); !written) {
        return written;
    }

    return data.SetWorldState(map.Value().value, bytes.View());
}

Result<void> WorldSaveSubsystem::OnMainLevelPreparing(World& world, AssetId level) noexcept {
    if (!state_ || state_->opened) {
        return Result<void>::Success();
    }

    if (!state_->pending) {
        state_->source = GetEngineSubsystem<WorldSaveEngineSubsystem>(world);
        if (state_->source != nullptr) {
            state_->pending = state_->source->TakePending();
        }
    }

    if (!state_->pending) {
        return Result<void>::Success();
    }

    // 앞서 준비한 맵을 버리고 다른 맵을 준비할 수도 있다. 그때마다 다시 고른다.
    SavedWorld selected(allocator_);
    if (const auto* entry = state_->pending->Find(level.value); entry != nullptr) {
        auto read = ReadSavedWorld(allocator_, entry->bytes.View());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        selected = Move(read.Value());
    }

    state_->saved = Move(selected);
    return Result<void>::Success();
}

bool WorldSaveSubsystem::HasSavedValues() const noexcept {
    return state_ && (state_->saved.actors.Count() != 0 || state_->spawned.IsRespawning());
}

bool WorldSaveSubsystem::IsRespawning() const noexcept {
    return state_ && state_->spawned.IsRespawning();
}

Result<void> WorldSaveSubsystem::ApplySavedValues(ConstructionContext& transaction,
                                                  Span<const StagedSavedActor> actors) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    for (const StagedSavedActor& staged : actors) {
        if (auto applied = state_->spawned.Apply(transaction, staged); !applied) {
            return applied;
        }

        SavedActor* saved = state_->saved.actors.Find(staged.entity);
        if (saved == nullptr || state_->saved.removed.Contains(staged.entity)) {
            continue;
        }

        if (auto applied =
                ApplySavedActor(allocator_, transaction, staged.actor, staged.entity, *saved);
            !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

SavedActorArrival WorldSaveSubsystem::OnActorArriving(World& world, ObjectHandle actor,
                                                      const Guid& entity) noexcept {
    SavedActorArrival arrival;
    if (!state_) {
        return arrival;
    }

    if (!world.IsActorFromLevel(actor)) {
        arrival = state_->spawned.Arrive(entity);
        if (const SavedActor* values = state_->spawned.Restoring(entity);
            values != nullptr && !arrival.removed) {
            NotifyRestoredObjects(world, actor, *values);
        }

        return arrival;
    }

    if (const bool* onClients = state_->saved.removed.Find(entity); onClients != nullptr) {
        arrival.removed = true;
        arrival.replicated = *onClients;
        return arrival;
    }

    if (auto tracked = state_->tracker.Track(world, actor, entity, arrival); !tracked) {
        Log::Error(LogWorldSave,
                   "Some values of actor {Entity} will not be saved with the world: {Error}",
                   entity, ErrorCodeName(tracked.Error()));
    }

    if (const SavedActor* values = state_->saved.actors.Find(entity); values != nullptr) {
        arrival.restored = true;
        NotifyRestoredObjects(world, actor, *values);
    }

    return arrival;
}

void WorldSaveSubsystem::OnLevelReady(World& world, ObjectHandle level) noexcept {
    if (!state_) {
        return;
    }

    const bool main = level == world.MainLevel();
    if (main) {
        // 나중에 올라올 셀의 prefab도 여기서 넘겨받는다.
        state_->opened = true;
        state_->spawned.HoldPrefabs(world);
        state_->pending.Reset();
    }

    state_->spawned.Respawn(world, level);
}

void WorldSaveSubsystem::OnPrefabSpawned(World& world,
                                         const SpawnedPrefabInstance& spawned) noexcept {
    if (state_) {
        state_->spawned.AddInstance(world, spawned);
    }
}

void WorldSaveSubsystem::OnActorDestroyed(World&, ObjectHandle, const Guid& entity,
                                          bool onClients) noexcept {
    if (state_) {
        state_->AddRemoved(entity, onClients);
    }
}

Result<void> WorldSaveSubsystem::ApplySavedChildValues(ConstructionContext& transaction,
                                                       const SavedChildActor& child) noexcept {
    return state_ ? state_->children.Apply(transaction, child) : Result<void>::Success();
}

void WorldSaveSubsystem::OnChildActorArriving(World& world, const SavedChildActor& child) noexcept {
    if (state_) {
        state_->children.Track(world, child);
    }
}

void WorldSaveSubsystem::OnChildActorEnded(const Guid& entity, bool failed) noexcept {
    if (state_) {
        state_->children.End(entity, failed);
    }
}

void WorldSaveSubsystem::OnLevelChange(void* owner, World& world, ObjectHandle level,
                                       LevelChange change) noexcept {
    auto& self = *static_cast<WorldSaveSubsystem*>(owner);
    if (change == LevelChange::Removing && self.state_) {
        if (auto settled = self.state_->SettleDestroys(world); !settled) {
            Log::Error(LogWorldSave,
                       "Actors whose destruction was just requested may come back with their "
                       "level: {Error}",
                       ErrorCodeName(settled.Error()));
        }

        self.state_->tracker.CaptureLevel(world, level);
        self.state_->children.CaptureLevel(world, level, self.state_->spawned.Leaving());
        self.state_->spawned.CaptureLevel(world, level);
        // 버리지 못한 것은 다음에 버린다. 파일에는 쓰지 않는다.
        (void)self.state_->DropRootlessChildren(world, level);
    }
}

} // namespace rocks
