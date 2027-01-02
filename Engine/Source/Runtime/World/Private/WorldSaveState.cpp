#include "WorldInternal.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSaveSource.h>

// 저장 상태 접점을 부르는 쪽이다(Docs/Design/SaveGame.ko.md 7절): 공개 전 값 쓰기, 깨우기 전 파괴와
// 위치.
namespace rocks {

Result<void> World::SetSaveSource(WorldSaveSource* source) noexcept {
    // 물리 장면 접점과 같은 규칙이다. 진행 중에 바뀌면 파괴 기록이 둘로 갈린다.
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (source != nullptr && saveSource_ != nullptr && saveSource_ != source) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    saveSource_ = source;
    return Result<void>::Success();
}

Result<void> World::ApplySavedActorValues(ConstructionContext& transaction,
                                          const Guid& levelInstanceGuid,
                                          Span<const ObjectHandle> nodes,
                                          Span<const Guid> localEntities) noexcept {
    if (saveSource_ == nullptr || !saveSource_->HasSavedValues()) {
        return Result<void>::Success();
    }

    if (!localEntities.IsEmpty() && localEntities.Size() != nodes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<StagedSavedActor> actors(allocator_);
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index].IsNull()) {
            continue;
        }

        auto actor = transaction.Get<Actor>(nodes[index]);
        if (!actor) {
            // Level과 Component 노드는 건너뛴다.
            if (actor.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(actor.Error());
        }

        const Guid local =
            localEntities.IsEmpty() ? actor.Value()->GetEntityGuid() : localEntities[index];
        StagedSavedActor staged;
        staged.actor = nodes[index];
        staged.entity = levelInstanceGuid == Guid{}
                            ? local
                            : DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid, local);
        if (auto pushed = actors.TryPushBack(staged); !pushed) {
            return pushed;
        }
    }

    return saveSource_->ApplySavedValues(transaction, actors.View());
}

bool World::RestoresSavedValues(bool fromLevel) const noexcept {
    return saveSource_ != nullptr && (fromLevel || saveSource_->IsRespawning());
}

Result<void> World::PrepareSavedState(AssetId level) noexcept {
    return saveSource_ != nullptr ? saveSource_->OnMainLevelPreparing(*this, level)
                                  : Result<void>::Success();
}

void World::RestoreSpawnedActors(ObjectHandle level) noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    // 배치의 hook이 그 레벨을 지웠을 수 있다.
    if (saveSource_ != nullptr && record != nullptr && !record->pendingDestroy) {
        saveSource_->OnLevelReady(*this, level);
    }
}

void World::NotifyPrefabSpawned(const SpawnedPrefabInstance& spawned) noexcept {
    if (saveSource_ == nullptr) {
        return;
    }

    for (const ObjectHandle actor : spawned.actors) {
        auto saves = SavesActor(actor);
        if (saves && saves.Value()) {
            SpawnedPrefabInstance told = spawned;
            told.byMapCode = !CreatesRuntimeObjects() && !saveSource_->IsRespawning();
            saveSource_->OnPrefabSpawned(*this, told);
            return;
        }
    }
}

Result<bool> World::SavesActor(ObjectHandle actor) noexcept {
    // 자식 Actor는 되살린 부모가 다시 만든다. 따로 저장하면 둘이 된다(47.4절).
    if (!ParentComponentOf(actor).IsNull()) {
        return Result<bool>::Success(false);
    }

    auto saves = With<Actor>(actor, [](Actor& value) noexcept { return value.SavesWithWorld(); });
    if (saves && saves.Value() && scriptObjectHost_ != nullptr) {
        return Result<bool>::Success(scriptObjectHost_->MaySaveWithWorld(actor));
    }

    return saves;
}

void World::NotifySavedValuesRestored(ObjectHandle object) noexcept {
    if (scriptObjectHost_ != nullptr) {
        scriptObjectHost_->OnSavedValuesRestored(object);
    }
}

bool World::SavesField(ObjectHandle object, const Guid& field) noexcept {
    // Actor면 TypeMismatch다.
    const auto saves = With<Component>(
        object, [&](Component& component) noexcept { return component.SavesField(field); });
    return !saves || saves.Value();
}

Result<void> World::NotifySavingState(ObjectHandle object) noexcept {
    Result<void> filled = Result<void>::Success();
    (void)With<Component>(
        object, [&](Component& component) noexcept { filled = component.OnSavingWorldState(); });
    return filled;
}

void World::NotifyStateSaved(ObjectHandle object) noexcept {
    (void)With<Component>(object,
                          [](Component& component) noexcept { component.OnWorldStateSaved(); });
}

bool World::IsActorFromLevel(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->fromLevel;
}

void World::ReceiveSavedActorState(detail::ActorBatch& batch) noexcept {
    if (!RestoresSavedValues(batch.fromLevel)) {
        return;
    }

    for (const detail::BatchActor& actor : batch.actors) {
        const SavedActorArrival arrival =
            saveSource_->OnActorArriving(*this, actor.handle, actor.entityId);
        if (const ActorRecord* record = FindActorRecord(actor.handle); record != nullptr) {
            NoteSavedNetActor(*record, arrival);
        }

        // WorldSettings와 레벨 스크립트는 레벨과 수명이 같다. 게임이 지울 수 없으므로 기록도 없다.
        if (arrival.removed && !actor.levelScript && !IsProtectedWorldSettings(actor.handle)) {
            if (auto destroyed = DestroyActorFor(actor.handle, EndPlayReason::RemovedFromWorld);
                !destroyed) {
                Log::Error(LogWorld,
                           "Actor {Entity} was destroyed in the saved world state but could not be "
                           "removed: {Error}",
                           actor.entityId, ErrorCodeName(destroyed.Error()));
            }

            continue;
        }

        if (arrival.placeRoot) {
            PlaceSavedRoot(actor.root, arrival.rootWorld);
        }
    }
}

void World::PlaceSavedRoot(ObjectHandle root, const Transform& world) noexcept {
    // 등록 전이라 알림 없이 상대 값을 바꾼다(레벨 Transform 적용과 같다).
    (void)With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        if (!scene.Parent().IsNull() || !world.IsValid()) {
            return;
        }

        Transform relative = world;
        if (scene.anchored_) {
            // prefab 인스턴스의 앵커를 지킨다. 그래야 인스턴스를 옮길 때 이 Actor도 따라간다. 역이
            // 없거나 앵커 frame(중첩 경로 행렬)이 있으면 앵커를 버리고 World 값을 그대로 쓴다.
            auto inverse = scene.AnchorTransform().TryInverse();
            auto local = inverse && FindComponentAnchorFrame(root) == nullptr
                             ? Transform::TryMultiply(world, inverse.Value())
                             : Result<Transform>::Failure(ErrorCode::Unsupported);
            if (local) {
                relative = local.Value();
            } else {
                scene.DropAnchor();
            }
        }

        scene.relative_ = relative;
        scene.MarkDirty();
    });
}

} // namespace rocks
