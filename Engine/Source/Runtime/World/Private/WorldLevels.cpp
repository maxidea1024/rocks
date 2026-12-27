#include "WorldInternal.h"

#include <Object/ConstructionContext.h>
#include <Base/InitializerList.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

namespace rocks {

// --- Level ---

World::LevelRecord* World::FindLevelRecord(ObjectHandle level) noexcept {
    for (LevelRecord& record : levels_) {
        if (record.handle == level) {
            return &record;
        }
    }

    return nullptr;
}

const World::LevelRecord* World::FindLevelRecord(ObjectHandle level) const noexcept {
    for (const LevelRecord& record : levels_) {
        if (record.handle == level) {
            return &record;
        }
    }

    return nullptr;
}

bool World::HasLevel(ObjectHandle level) const noexcept {
    return FindLevelRecord(level) != nullptr;
}

Result<ObjectHandle> World::CreateLevelInternal(StringView name, bool persistent) noexcept {
    auto reserved = levels_.TryEnsureCapacity(levels_.Size() + 1);
    if (!reserved) {
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    // Level은 클러스터 루트다(13.3절). Spawn·AddComponent가 소속 Actor·Component를 가입시킨다.
    // Level 타입이 완전한 필드 배치가 아니거나 클러스터를 끈 World(WorldDesc::levelClusters)면
    // 클러스터 없이 둔다(지정이 Unsupported다).
    ConstructionContext transaction(objects_, Access(), CreationKey());
    auto pending = transaction.Create<Level>(ObjectTypeIdOf<Level>());
    if (!pending) {
        return Result<ObjectHandle>::Failure(pending.Error());
    }

    auto rooted = transaction.SetClusterRoot(pending.Value());
    if (!rooted && rooted.Error() != ErrorCode::Unsupported) {
        return Result<ObjectHandle>::Failure(rooted.Error());
    }

    auto committed = transaction.Commit();
    if (!committed) {
        return Result<ObjectHandle>::Failure(committed.Error());
    }

    const ObjectHandle handle = committed.Value().Handle();
    auto created = objects_.TryPin<Level>(Access(), handle);
    committed.Value().Reset();
    if (!created) {
        return Result<ObjectHandle>::Failure(created.Error());
    }

    auto configured = With<Level>(handle, [&](Level& level) noexcept {
        level.world_ = this;
        level.persistent_ = persistent;
        return level.name_.TryAssign(name);
    });
    if (!configured) {
        RequestDestroyOwned(handle);
        return Result<ObjectHandle>::Failure(configured.Error());
    }

    auto indexed = levelSlots_.Insert(handle.slot, 0);
    if (!indexed) {
        RequestDestroyOwned(handle);
        return Result<ObjectHandle>::Failure(indexed.Error());
    }

    // 용량을 위에서 확보했으므로 실패하지 않는다.
    auto added = levels_.TryEmplaceBack();
    added.Value()->root = Move(created.Value());
    added.Value()->handle = handle;
    added.Value()->clustered = static_cast<bool>(rooted);
    return Result<ObjectHandle>::Success(handle);
}

Result<ObjectHandle> World::CreateLevel(StringView name) noexcept {
    if (!CanMutate()) {
        return Result<ObjectHandle>::Failure(
            state_ == WorldState::Created ? ErrorCode::InvalidArgument : ErrorCode::ShuttingDown);
    }

    if (auto allowed = CheckEditorButtonChange("Creating a level"); !allowed) {
        return Result<ObjectHandle>::Failure(allowed.Error());
    }

    ObjectAccessScope scope(Access());
    auto created = CreateLevelInternal(name, false);
    if (!created || kind_ != WorldKind::Editor) {
        return created;
    }

    // 편집 World의 Level은 저장할 수 있게 WorldSettings를 0번에 둔다(Docs/Design/WorldSettings
    // 2.3절). 실패하면 만든 Level을 파괴한다 — 생성 도중 실패한 Actor는 파괴 대기에 있으므로 정리
    // 단계가 그 Actor를 정리한 뒤 Level을 회수한다(없으면 hook 밖에서 바로). 편집 World는 스크립트
    // 진입이 없어 DestroyLevel은 실패하지 않는다.
    if (auto settings = SpawnLevelWorldSettings(created.Value(), true); !settings) {
        auto removed = DestroyLevel(created.Value());
        (void)removed;
        return Result<ObjectHandle>::Failure(settings.Error());
    }

    return created;
}

Result<void> World::DestroyLevel(ObjectHandle level) noexcept {
    if (auto allowed = CheckEditorButtonChange("Destroying a level"); !allowed) {
        return allowed;
    }

    // 스크립트 진입 안의 Level 파괴는 아직 지연 규칙이 없다(7.4절 ERD104 — 그 native가 생길 때
    // 정한다).
    if (scriptEntryDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 레벨 listener 안에서는 World 구조를 바꾸지 않는다(Docs/Design/Ignis 14.6.6절 — 편입 알림
    // 뒤 편입이 이어서 그 Level의 Actor를 다룬다).
    if (notifyingLevels_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (level == persistentLevel_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (record->pendingDestroy) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(Access());
    record->pendingDestroy = true;
    ++placedRevision_;
    const bool announced = record->announced;
    // 주 Level이면 요청 때 주 표시를 지운다(Docs/Design/WorldSettings 2.4절 — 유효 WorldSettings가
    // persistent Level의 것으로 돌아간다. 알림은 아래 파괴 요청을 마친 뒤). 지우기는 레벨 listener
    // Removing 뒤다 — 알림 안에서도 MainLevel()이 그 Level이다(Docs/Design/Ignis 14.6.8절).
    const bool wasMain = level == mainLevel_;
    ReleaseEntityLinks(level);
    // Level 객체가 World API 밖에서 파괴됐으면(우회 파괴 복구) 빌릴 수 없어 pendingDestroy_를 켜지
    // 않는다 — 그 Level은 곧 회수되고 World 쪽 판단은 레코드의 pendingDestroy로 한다.
    auto marked = With<Level>(level, [](Level& value) noexcept { value.pendingDestroy_ = true; });
    (void)marked;
    // 내비게이션이 그 레벨 데이터의 tile을 뗀다(Docs/Design/Navigation 5.4절 — 첫 요청에서 한 번,
    // Actor 파괴를 큐에 넣기 전).
    if (navigationSystem_ != nullptr) {
        navigationSystem_->OnLevelRemoving(level);
    }

    // 레벨 listener도 같은 자리다(Docs/Design/Ignis 14.6.6절 — 조명 등록부가 자료를 놓는다).
    // Adopted를 알린 Level만 알린다(CreateLevel로 만든 Level은 알리지 않는다).
    if (announced) {
        NotifyLevelListeners(level, LevelChange::Removing);
    }

    if (wasMain) {
        mainLevel_ = {};
    }

    // 레벨 스크립트를 먼저 큐에 넣는다 — 정리 round가 큐 순서라 그 Disable·Destroy가 다른 Actor보다
    // 먼저 돈다(Docs/Design/LevelScript 11.6절). Level을 빌리기 전에 넣어 간선 끊기(Level 필드
    // 대입)가 아래 Borrow와 겹치지 않게 한다.
    const LevelRecord* scripted = FindLevelRecord(level);
    if (const ObjectHandle script = scripted != nullptr ? scripted->levelScript : ObjectHandle{};
        !script.IsNull()) {
        auto destroyed = DestroyActorFor(script, EndPlayReason::RemovedFromWorld);
        (void)destroyed;
    }

    // 소속 Actor를 모두 파괴 대기로 만든다(hook 없음). 정리 단계가 Actor를 정리한 뒤 Level을
    // 회수한다. Level 배열만 훑는다(World 전체 Actor가 아니라 — Level이 정리 중이면 Actor 파괴는
    // 배열을 고치지 않는다).
    auto listed = With<Level>(level, [&](Level& owner) noexcept {
        // 배치 목록과 실행 중 생성 목록 모두다(Docs/Design/Prefab 12.2절).
        for (const ObjectRefArray<Actor>* list : {&owner.actors_, &owner.spawnedActors_}) {
            for (usize at = 0; at < list->Size(); ++at) {
                const ActorRecord* actor = FindActorRecord((*list)[at]);
                if (actor != nullptr && actor->state != ActorState::PendingDestroy) {
                    auto destroyed =
                        DestroyActorFor(actor->handle, EndPlayReason::RemovedFromWorld);
                    (void)destroyed;
                }
            }
        }
    });
    if (!listed) {
        // Level 객체가 World API 밖에서 파괴돼(DestroyRequested) 빌릴 수 없다(우회 파괴 복구). 소속
        // Actor를 World 레코드에서 찾는다 — 이 계약 위반의 복구에서만 Actor 수에 비례한다.
        // DestroyActor는 큐에만 넣으므로 레코드를 훑는 동안 저장소가 바뀌지 않는다.
        for (const ActorRecord& actor : actors_) {
            if (actor.level == level && actor.state != ActorState::PendingDestroy) {
                auto destroyed = DestroyActorFor(actor.handle, EndPlayReason::RemovedFromWorld);
                (void)destroyed;
            }
        }
    }

    // Tick·hook 밖에서 요청했고 소속 Actor가 이미 없으면 바로 회수한다.
    if (!inTick_ && hookDepth_ == 0) {
        FinishLevelDestroys();
    }

    if (wasMain) {
        NotifyWorldSettingsIfChanged();
    }

    return Result<void>::Success();
}

void World::ReleaseLevel(usize index) noexcept {
    const ObjectHandle handle = levels_[index].handle;
    // 소속 Actor는 이미 모두 정리됐다. 남은 간선(정리 중 개별 제거를 생략한 경우)을 한 번에 비운다.
    auto cleared = With<Level>(handle, [&](Level& level) noexcept -> Result<void> {
        if (auto actors = objects_.ClearReferences(Access(), handle, level.actors_); !actors) {
            return actors;
        }

        return objects_.ClearReferences(Access(), handle, level.spawnedActors_);
    });
    (void)cleared;
    RootRef<Level> root = Move(levels_[index].root);
    // 살려 둔 것(레벨 패키지 lease 등)은 레코드를 지운 뒤 소멸시킨다(LevelPackage 6.8절 — 소속
    // Actor는 이미 정리됐다. 소멸자는 World를 부르지 않는다).
    UniquePtr<LevelKeepAlive> keepAlive = Move(levels_[index].keepAlive);
    auto removed = levels_.TryRemoveAt(index);
    (void)removed;
    levelSlots_.Erase(handle.slot);
    RequestDestroyOwned(handle);
    root.Reset();
    keepAlive.Reset();
    gcPending_ = true;
    destroyedDuringCycle_ = true;
}

Result<AssetId> World::GetLevelAsset(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::StaleHandle);
    }

    return Result<AssetId>::Success(record->levelAsset);
}

Result<int32> World::GetLevelStreamingCell(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<int32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<int32>::Success(record->streamingCell);
}

Result<bool> World::IsLevelBaseNavigation(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    return Result<bool>::Success(record->baseNavigation);
}

Result<Transform> World::GetLevelTransform(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<Transform>::Failure(ErrorCode::StaleHandle);
    }

    return Result<Transform>::Success(record->levelTransform);
}

Result<AssetId> World::GetLevelLightingData(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::StaleHandle);
    }

    return Result<AssetId>::Success(record->lightingData);
}

Result<SharedPtr<const LevelLightingPayload>>
World::GetLevelLightingPayload(ObjectHandle level) const noexcept {
    using Out = Result<SharedPtr<const LevelLightingPayload>>;
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    return Out::Success(record->lightingPayload);
}

Result<void> World::SetLevelLightingData(ObjectHandle level, AssetId lightingData) noexcept {
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->pendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (!record->announced || !(record->instanceGuid == Guid{}) ||
        record->streamingCell != NoStreamingCell || record->lightingPayload) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (notifyingLevels_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    record->lightingData = lightingData;
    NotifyLevelListeners(level, LevelChange::LightingDataChanged);
    return Result<void>::Success();
}

Result<bool> World::IsLevelPendingDestroy(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    return Result<bool>::Success(record->pendingDestroy);
}

Result<void> World::AddLevelListener(LevelListener listener, void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (notifyingLevels_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const LevelListenerEntry& entry : levelListeners_) {
        if (entry.listener == listener && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    LevelListenerEntry entry;
    entry.listener = listener;
    entry.owner = owner;
    return levelListeners_.TryPushBack(entry) ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> World::RemoveLevelListener(LevelListener listener, void* owner) noexcept {
    if (notifyingLevels_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < levelListeners_.Size(); ++index) {
        const LevelListenerEntry& entry = levelListeners_[index];
        if (entry.listener == listener && entry.owner == owner) {
            (void)levelListeners_.TryRemoveAt(index);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> World::NotifyLevelAdoptionFinished(ObjectHandle level) noexcept {
    if (notifyingLevels_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->pendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (!record->announced) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (record->adoptionFinished) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    record->adoptionFinished = true;
    ++placedRevision_;
    SortPlacedNetActors(*record);
    NotifyLevelListeners(level, LevelChange::AdoptionFinished);
    return Result<void>::Success();
}

void World::NotifyLevelListeners(ObjectHandle level, LevelChange change) noexcept {
    // listener 안에서 다시 알릴 일(Level 편입·파괴)은 hook 규칙이 막는다. 목록은 알리는 동안
    // 바뀌지 않는다(추가·제거 Busy).
    if (levelListeners_.IsEmpty()) {
        return;
    }

    const bool outer = notifyingLevels_;
    notifyingLevels_ = true;
    {
        HookScope hooks(*this);
        for (const LevelListenerEntry& entry : levelListeners_) {
            entry.listener(entry.owner, *this, level, change);
        }
    }

    notifyingLevels_ = outer;
}

void World::FinishLevelDestroys() noexcept {
    for (usize index = levels_.Size(); index > 0; --index) {
        if (levels_[index - 1].pendingDestroy && levels_[index - 1].actorCount == 0) {
            ReleaseLevel(index - 1);
        }
    }
}

void World::DetachFromLevel(ObjectHandle level, const ActorRecord& record) noexcept {
    // 게임 World는 끝 원소를 이 Actor 자리로 옮기고 끝을 지운다(O(1) — RemoveReferenceAtSwap은
    // 옮기는 원소를 다시 검증하지 않으므로 끝 Actor가 World API 밖에서 파괴돼 DestroyRequested여도
    // 성공한다). 옮긴 Actor의 위치를 고친다. 이 경로의 실패(파괴 정리는 안전 지점에서만 하고 World
    // Registry에는 관찰자가 없다)는 일어날 수 없으므로 Fatal로 막는다 — 버리면 지울 Actor가 배열에
    // 남는다.
    auto detached = With<Level>(level, [&](Level& owner) noexcept {
        // 실행 중 생성 목록은 World 종류와 무관하게 끝 원소와 바꿔 뗀다(순서가 저장 값이 아니다 —
        // Docs/Design/Prefab 12.2절).
        ObjectRefArray<Actor>& list = record.spawnedList ? owner.spawnedActors_ : owner.actors_;
        const uint32 at = record.levelPosition;
        if (list.IsEmpty() || at >= list.Size() || list[at] != record.handle) {
            platform::Fatal("Actor record position diverged from its Level array");
        }

        // 편집 World는 순서를 지켜 뗀다(Docs/Design/LevelPackage/06-World.ko.md 6.2절 — 소유 배열
        // 순서는 저장 값이라 삭제 → undo → 저장이 byte를 바꾸지 않게. UE는 자리를 null로 두고
        // 순서를 지켜 압축한다). 뒤 원소가 당겨지므로 그 Actor들의 위치를 고친다(O(n) — 큰 레벨의
        // 대량 삭제가 느리면 일괄 압축으로 바꾼다).
        if (Kind() == WorldKind::Editor && !record.spawnedList) {
            if (auto removed = objects_.RemoveReferenceAt(Access(), level, owner.actors_, at);
                !removed) {
                platform::Fatal(detail::LevelDetachFailureMessage(removed.Error()));
            }

            for (usize index = at; index < owner.actors_.Size(); ++index) {
                ActorRecord* shifted = FindActorRecord(owner.actors_[index]);
                if (shifted == nullptr) {
                    platform::Fatal("Level array holds an actor without a record");
                }

                shifted->levelPosition = static_cast<uint32>(index);
            }

            return;
        }

        const usize last = list.Size() - 1;
        const ObjectHandle moved = list[last];
        if (auto removed = objects_.RemoveReferenceAtSwap(Access(), level, list, at); !removed) {
            platform::Fatal(detail::LevelDetachFailureMessage(removed.Error()));
        }

        if (at != last) {
            ActorRecord* movedRecord = FindActorRecord(moved);
            if (movedRecord == nullptr) {
                platform::Fatal("Level array holds an actor without a record");
            }

            movedRecord->levelPosition = at;
        }
    });
    // Level 객체 자체가 World API 밖에서 파괴됐으면(DestroyRequested — 다음 복구가 Level을
    // 정리한다) 배열은 Level과 함께 사라지므로 뗄 것이 없다. 그 밖의 실패(회수된 Level의 레코드
    // 등)는 복구가 매 GC step 전에 돌아 일어날 수 없다.
    if (!detached && detached.Error() != ErrorCode::Destroyed) {
        platform::Fatal("World could not borrow the Level of an actor it destroys");
    }
}

} // namespace rocks
