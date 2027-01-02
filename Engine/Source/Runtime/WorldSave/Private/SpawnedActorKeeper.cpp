#include "SpawnedActorKeeper.h"
#include "ActorCapture.h"
#include "WorldSaveLog.h"

#include <Object/ConstructionContext.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

namespace rocks::world_save {

namespace {

// level을 다시 열어도 같은 값이다. 에셋도 인스턴스도 아닌 레벨이면 거짓이다.
bool MakeLevelKey(World& world, ObjectHandle level, SavedLevelKey& out) noexcept {
    out = {};
    if (level == world.PersistentLevel()) {
        return true;
    }

    auto asset = world.GetLevelAsset(level);
    auto instance = world.GetLevelInstanceGuid(level);
    auto cell = world.GetLevelStreamingCell(level);
    if (!asset || !instance || !cell || asset.Value().IsNull()) {
        return false;
    }

    out.asset = asset.Value();
    out.instance = instance.Value();
    out.cell = cell.Value();
    return true;
}

bool IsLeaving(World& world, ObjectHandle level) noexcept {
    auto leaving = world.IsLevelPendingDestroy(level);
    return !leaving || leaving.Value();
}

AssetManager* FindAssets(World& world) noexcept {
    auto* prefabs = world.GetSubsystem<PrefabSubsystem>();
    return prefabs != nullptr ? prefabs->Manager() : nullptr;
}

// prefab을 상주시킨다. 상주가 아니면 lease는 비어 있다.
void HoldPrefab(World& world, SavedSpawn& spawn) noexcept {
    AssetManager* assets = FindAssets(world);
    if (assets == nullptr || spawn.kind != SavedSpawnKind::Prefab || spawn.lease.IsValid()) {
        return;
    }

    if (auto lease = assets->AcquireResidentLease(AssetId{spawn.source}); lease) {
        spawn.lease = Move(lease.Value());
    }
}

} // namespace

Result<void> SpawnedActorKeeper::SetLeaving(Span<const ObjectHandle> actors) noexcept {
    leaving_.Clear();
    for (const ObjectHandle actor : actors) {
        if (auto added = leaving_.Add(actor); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

bool SpawnedActorKeeper::IsAlive(World& world, ObjectHandle actor) const noexcept {
    return !actor.IsNull() && !world.IsPendingDestroy(actor) && !leaving_.Contains(actor);
}

void SpawnedActorKeeper::AddInstance(World& world, const SpawnedPrefabInstance& spawned) noexcept {
    if (instances_.Count() >= pruneAt_) {
        ForgetDeadInstances(world);
        pruneAt_ = instances_.Count() * 2 < 64 ? 64 : instances_.Count() * 2;
    }

    if (auto recorded = RecordInstance(world, spawned); !recorded) {
        Log::Error(LogWorldSave,
                   "The prefab instance {Instance} will not be saved with the world: {Error}",
                   spawned.instance, ErrorCodeName(recorded.Error()));
    }
}

Result<void> SpawnedActorKeeper::RecordInstance(World& world,
                                                const SpawnedPrefabInstance& spawned) noexcept {
    Instance instance(allocator_);
    instance.prefab = spawned.prefab;
    instance.transform = spawned.transform;
    instance.overridden = spawned.overridden;
    instance.byMapCode = spawned.byMapCode;
    for (const ObjectHandle actor : spawned.actors) {
        const Guid entity = world.GetEntityId(actor);
        if (entity == Guid{}) {
            continue;
        }

        if (auto pushed = instance.actors.TryPushBack(entity); !pushed) {
            return pushed;
        }
    }

    // 지금 원형에 없는 Actor의 기록도 지운 것으로 이어 간다.
    if (current_ != nullptr && current_->kind == SavedSpawnKind::Prefab &&
        current_->id == spawned.instance) {
        for (const Guid& entity : current_->removed) {
            if (instance.actors.Contains(entity)) {
                continue;
            }

            if (auto pushed = instance.actors.TryPushBack(entity); !pushed) {
                return pushed;
            }
        }
    }

    for (const Guid& entity : instance.actors) {
        if (auto owned = owners_.InsertOrAssign(entity, spawned.instance); !owned) {
            return Result<void>::Failure(owned.Error());
        }
    }

    auto added = instances_.InsertOrAssign(spawned.instance, Move(instance));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void SpawnedActorKeeper::ForgetDeadInstances(World& world) noexcept {
    (void)instances_.EraseIf([&](const Guid&, const Instance& instance) noexcept {
        for (const Guid& entity : instance.actors) {
            if (IsAlive(world, world.FindActorByEntityId(entity))) {
                return false;
            }
        }

        for (const Guid& entity : instance.actors) {
            owners_.Erase(entity);
        }

        return true;
    });
}

bool SpawnedActorKeeper::WarnOnce(const Guid& entity) noexcept {
    if (warned_.Contains(entity)) {
        return false;
    }

    // 적지 못하면 경고가 한 번 더 나올 뿐이다.
    (void)warned_.Add(entity);
    return true;
}

void SpawnedActorKeeper::WarnMapActor(const Guid& entity) noexcept {
    if (WarnOnce(entity)) {
        Log::Warning(LogWorldSave,
                     "Actor {Entity} is not saved, because the map created it before play began "
                     "and creates it again every time. Spawn it during play to save it with the "
                     "world",
                     entity);
    }
}

Result<void> SpawnedActorKeeper::CaptureLive(World& world, Array<SavedSpawn>& out) noexcept {
    Array<ObjectHandle> levels(allocator_);
    ErrorCode failure = ErrorCode::None;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (auto pushed = levels.TryPushBack(level); !pushed) {
            failure = pushed.Error();
        }
    });
    if (failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    for (const ObjectHandle level : levels) {
        if (auto captured = CaptureFrom(world, level, out); !captured) {
            return captured;
        }

        if (auto reported = ReportMapActors(world, level); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> SpawnedActorKeeper::ReportMapActors(World& world, ObjectHandle level) noexcept {
    Array<ObjectHandle> actors(allocator_);
    auto listed = world.With<Level>(
        level, [&](Level& value) noexcept { return actors.TryAppend(value.Actors()); });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle actor : actors) {
        if (!IsAlive(world, actor) || world.IsActorFromLevel(actor)) {
            continue;
        }

        auto saves = world.SavesActor(actor);
        if (saves && saves.Value()) {
            WarnMapActor(world.GetEntityId(actor));
        }
    }

    return Result<void>::Success();
}

void SpawnedActorKeeper::CaptureLevel(World& world, ObjectHandle level) noexcept {
    Array<SavedSpawn> leaving(allocator_);
    auto captured = CaptureFrom(world, level, leaving);
    for (SavedSpawn& spawn : leaving) {
        HoldPrefab(world, spawn);
        if (captured) {
            captured = saved_.spawned.TryPushBack(Move(spawn));
        }
    }

    if (!captured) {
        Log::Error(LogWorldSave,
                   "Some actors that the game spawned could not be kept while their level leaves "
                   "the world: {Error}",
                   ErrorCodeName(captured.Error()));
    }
}

Result<void> SpawnedActorKeeper::CaptureFrom(World& world, ObjectHandle level,
                                             Array<SavedSpawn>& out) noexcept {
    Array<ObjectHandle> actors(allocator_);
    auto listed = world.With<Level>(
        level, [&](Level& value) noexcept { return actors.TryAppend(value.SpawnedActors()); });
    if (!listed) {
        return listed;
    }

    SavedLevelKey key;
    const bool identified = MakeLevelKey(world, level, key);
    HashSet<Guid> captured(allocator_);
    for (const ObjectHandle actor : actors) {
        if (!IsAlive(world, actor) || world.IsActorFromLevel(actor)) {
            continue;
        }

        auto saves = world.SavesActor(actor);
        if (!saves) {
            // World 밖에서 파괴된 Actor다.
            if (saves.Error() == ErrorCode::Destroyed || saves.Error() == ErrorCode::StaleHandle) {
                continue;
            }

            return Result<void>::Failure(saves.Error());
        }

        if (!saves.Value()) {
            continue;
        }

        const Guid entity = world.GetEntityId(actor);
        if (!identified) {
            if (WarnOnce(entity)) {
                Log::Warning(LogWorldSave,
                             "Actor {Entity} is not saved, because its level is not an asset and "
                             "cannot be found again",
                             entity);
            }

            continue;
        }

        if (const Guid* owner = owners_.Find(entity); owner != nullptr) {
            const Guid id = *owner;
            Instance* instance = instances_.Find(id);
            if (instance == nullptr || captured.Contains(id)) {
                continue;
            }

            if (instance->byMapCode) {
                WarnMapActor(entity);
                continue;
            }

            if (auto added = captured.Add(id); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto saved = CaptureInstance(world, id, *instance, key, out); !saved) {
                return saved;
            }

            continue;
        }

        auto origin = world.Objects().GetOrigin(world.Access(), actor);
        if (origin && (origin.Value() == ObjectOrigin::PrefabNode ||
                       origin.Value() == ObjectOrigin::InstanceAdded)) {
            if (WarnOnce(entity)) {
                Log::Warning(LogWorldSave,
                             "Actor {Entity} is not saved, because its prefab did not save with "
                             "the world when it was spawned. Turn on savesWithWorld in the prefab",
                             entity);
            }

            continue;
        }

        if (auto saved = CaptureSingle(world, actor, entity, key, out); !saved) {
            return saved;
        }
    }

    return Result<void>::Success();
}

Result<void> SpawnedActorKeeper::CaptureSingle(World& world, ObjectHandle actor, const Guid& entity,
                                               const SavedLevelKey& level,
                                               Array<SavedSpawn>& out) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    SavedSpawn spawn(allocator_);
    spawn.level = level;
    spawn.kind = SavedSpawnKind::Class;
    spawn.source = type.Value().Schema().id;
    spawn.id = entity;
    SavedActor state(allocator_);
    if (auto captured = CaptureWholeActor(allocator_, world, actor, entity, state); !captured) {
        return captured;
    }

    if (auto added = spawn.actors.Insert(entity, Move(state)); !added) {
        return Result<void>::Failure(added.Error());
    }

    return out.TryPushBack(Move(spawn));
}

Result<void> SpawnedActorKeeper::CaptureInstance(World& world, const Guid& id, Instance& instance,
                                                 const SavedLevelKey& level,
                                                 Array<SavedSpawn>& out) noexcept {
    if (instance.overridden && !instance.warned) {
        instance.warned = true;
        Log::Warning(LogWorldSave,
                     "The prefab instance {Instance} was spawned with overrides. They are not "
                     "saved, so it comes back without them",
                     id);
    }

    SavedSpawn spawn(allocator_);
    spawn.level = level;
    spawn.kind = SavedSpawnKind::Prefab;
    spawn.source = instance.prefab.value;
    spawn.id = id;
    spawn.transform = instance.transform;
    for (const Guid& entity : instance.actors) {
        const ObjectHandle actor = world.FindActorByEntityId(entity);
        if (!IsAlive(world, actor)) {
            if (auto pushed = spawn.removed.TryPushBack(entity); !pushed) {
                return pushed;
            }

            continue;
        }

        SavedActor state(allocator_);
        if (auto captured = CaptureWholeActor(allocator_, world, actor, entity, state); !captured) {
            return captured;
        }

        if (auto added = spawn.actors.Insert(entity, Move(state)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return out.TryPushBack(Move(spawn));
}

void SpawnedActorKeeper::HoldPrefabs(World& world) noexcept {
    for (SavedSpawn& spawn : saved_.spawned) {
        HoldPrefab(world, spawn);
    }
}

void SpawnedActorKeeper::Respawn(World& world, ObjectHandle level) noexcept {
    SavedLevelKey key;
    const bool identified = MakeLevelKey(world, level, key);
    const bool main = level == world.MainLevel();
    // 영구 레벨의 것은 주 레벨이 올라왔을 때 만든다.
    auto belongs = [&](const SavedSpawn& spawn) noexcept {
        return (identified && spawn.level == key) || (main && spawn.level == SavedLevelKey{});
    };
    for (SavedSpawn& spawn : saved_.spawned) {
        spawn.failed = spawn.failed && !belongs(spawn);
    }

    // hook이 다른 레벨을 올리거나 내려 목록이 바뀔 수 있다. 만들 것이 없을 때까지 훑는다. 아직
    // 만들지 않은 것은 목록에 남으므로 hook 안의 Capture에도 담긴다.
    for (bool progressed = true; progressed;) {
        progressed = false;
        for (usize index = 0; index < saved_.spawned.Size();) {
            if (IsLeaving(world, level)) {
                return;
            }

            SavedSpawn& found = saved_.spawned[index];
            if (found.failed || !belongs(found)) {
                ++index;
                continue;
            }

            progressed = true;
            const bool persistent = found.level == SavedLevelKey{};
            SavedSpawn spawn = Move(found);
            (void)saved_.spawned.TryRemoveAtSwap(index);
            if (SpawnAgain(world, persistent ? world.PersistentLevel() : level, spawn)) {
                continue;
            }

            // 만드는 hook이 레벨을 내렸으면 지금 상태가 이미 담겼다. 옛것을 버린다.
            bool captured = false;
            for (const SavedSpawn& other : saved_.spawned) {
                captured = captured || other.id == spawn.id;
            }

            if (captured) {
                continue;
            }

            spawn.failed = true;
            if (auto kept = saved_.spawned.TryPushBack(Move(spawn)); !kept) {
                Log::Error(LogWorldSave, "A saved actor could not be kept: {Error}",
                           ErrorCodeName(kept.Error()));
            }
        }
    }
}

bool SpawnedActorKeeper::SpawnAgain(World& world, ObjectHandle level, SavedSpawn& spawn) noexcept {
    SavedSpawn* const outer = current_;
    current_ = &spawn;
    const Result<void> spawned = spawn.kind == SavedSpawnKind::Prefab
                                     ? SpawnPrefabAgain(world, level, spawn)
                                     : SpawnActorAgain(world, level, spawn);
    current_ = outer;
    if (spawned) {
        return true;
    }

    if (spawned.Error() == ErrorCode::AlreadyExists) {
        Log::Warning(LogWorldSave,
                     "The saved actor {Id} is already in the world, so the saved one is dropped",
                     spawn.id);
        return true;
    }

    // 레벨이 내려가는 중이면 다음에 올라올 때 만든다.
    if (!IsLeaving(world, level)) {
        Log::Error(LogWorldSave,
                   "The saved actor {Id} ({Source}) could not be spawned again: {Error}. It stays "
                   "in the saved state",
                   spawn.id, spawn.source, ErrorCodeName(spawned.Error()));
    }

    KeepChildren(spawn);
    return false;
}

void SpawnedActorKeeper::KeepChildren(const SavedSpawn& spawn) noexcept {
    saved_.children.ForEach([&](const Guid&, SavedChild& child) noexcept {
        if (!child.rootFromLevel && spawn.actors.Contains(child.root)) {
            child.state = SavedChildState::Waiting;
        }
    });
}

Result<void> SpawnedActorKeeper::SpawnActorAgain(World& world, ObjectHandle level,
                                                 SavedSpawn& spawn) noexcept {
    SpawnParams params;
    params.level = level;
    params.entityGuid = spawn.id;
    params.spawnedDuringPlay = true;
    // 저장할 때 있던 자리다.
    params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    const SavedActor* state = spawn.actors.Find(spawn.id);
    if (state != nullptr && state->hasRoot) {
        params.transform = state->rootWorld;
        params.hasTransform = true;
        params.replacesRootTransform = true;
    }

    auto spawned = world.SpawnActor(spawn.source, params);
    return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
}

Result<void> SpawnedActorKeeper::SpawnPrefabAgain(World& world, ObjectHandle level,
                                                  SavedSpawn& spawn) noexcept {
    auto* subsystem = world.GetSubsystem<PrefabSubsystem>();
    if (subsystem == nullptr || subsystem->Prefabs() == nullptr ||
        subsystem->Manager() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!spawn.lease.IsValid()) {
        auto lease = subsystem->Manager()->AcquireResidentLease(AssetId{spawn.source});
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        spawn.lease = Move(lease.Value());
    }

    SpawnPrefabParams params;
    params.level = level;
    params.transform = spawn.transform;
    params.instanceGuid = spawn.id;
    // 저장할 때 있던 자리다.
    params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    auto spawned = SpawnPrefab(*subsystem->Prefabs(), spawn.lease, params);
    return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
}

Result<void> SpawnedActorKeeper::Apply(ConstructionContext& transaction,
                                       const StagedSavedActor& staged) noexcept {
    if (current_ == nullptr) {
        return Result<void>::Success();
    }

    SavedActor* state = current_->actors.Find(staged.entity);
    if (state == nullptr) {
        return Result<void>::Success();
    }

    // prefab은 원형의 값을 따른다. 클래스로 만든 것은 게임이 켰던 것을 잇는다.
    if (current_->kind == SavedSpawnKind::Class) {
        auto actor = transaction.GetForWrite<Actor>(staged.actor);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        actor.Value()->SetSavesWithWorld(true);
    }

    return ApplySavedActor(allocator_, transaction, staged.actor, staged.entity, *state);
}

const SavedActor* SpawnedActorKeeper::Restoring(const Guid& entity) const noexcept {
    return current_ != nullptr ? current_->actors.Find(entity) : nullptr;
}

SavedActorArrival SpawnedActorKeeper::Arrive(const Guid& entity) const noexcept {
    SavedActorArrival arrival;
    if (current_ == nullptr) {
        return arrival;
    }

    arrival.removed = current_->removed.Contains(entity);
    const SavedActor* state = current_->actors.Find(entity);
    if (state != nullptr && state->hasRoot) {
        arrival.placeRoot = true;
        arrival.rootWorld = state->rootWorld;
    }

    return arrival;
}

} // namespace rocks::world_save
