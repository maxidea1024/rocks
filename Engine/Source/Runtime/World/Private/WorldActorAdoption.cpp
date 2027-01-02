#include "WorldInternal.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldLog.h>
#include <World/World.h>

// Actor 묶음 편입이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2절 — 프리팹 spawn): Commit한 Actor
// 묶음을 기존 Level의 목록에 붙이고 레벨 편입과 같은 묶음 단계(Collect → Record → Finish)로
// 진행한다. 레벨 편입과 다른 점: 호출자가 Entity ID를 정하고, 구간마다 구움·바깥 부착·owner·장부
// 칸을 쓰고, hook을 구간 단위로 원자적으로 진행한다.
namespace rocks {

void World::DiscardUnadopted(Span<RootRef<Object>> roots) noexcept {
    ObjectAccessScope scope(Access());
    for (RootRef<Object>& root : roots) {
        const ObjectHandle handle = root.Handle();
        if (handle.IsNull()) {
            continue;
        }

        // 장부에 든 Actor·Component와 편입된 Level은 World API로만 파괴한다.
        const ComponentRecord* component = componentRecords_.Find(handle.slot);
        auto adoptedLevel =
            With<Level>(handle, [](Level& value) noexcept { return value.IsAdopted(); });
        const bool ledgered = FindActorRecord(handle) != nullptr ||
                              (component != nullptr && component->component == handle) ||
                              (adoptedLevel && adoptedLevel.Value());
        if (ledgered) {
            LogContextScope context("World", Name());
            Log::Error(
                LogWorld,
                "DiscardUnadopted was given object slot {Slot} that is already in the world; "
                "it is left alive (use DestroyActor, DestroyComponent or DestroyLevel)",
                handle.slot);
        } else {
            DiscardRestored(handle);
        }

        root.Reset();
    }
}

Result<ActorAdoption> World::AdoptActors(Span<RootRef<Object>> actors,
                                         const ActorAdoptOptions& options,
                                         Span<uint8> groupFailed) noexcept {
    using Out = Result<ActorAdoption>;
    if (options.failureCause != nullptr) {
        *options.failureCause = ActorAdoptFailure::None;
    }

    // actors는 늘 소비한다: 오류면 장부에 넣지 않은 채 모두 파괴 요청한다(클러스터 소속은 루트가
    // 살아 있으면 함께 살아 남으므로 부분 트리 노드마다 — DiscardRestored).
    auto discardAll = [&](ErrorCode error) noexcept {
        ObjectAccessScope scope(Access());
        for (RootRef<Object>& root : actors) {
            const ObjectHandle handle = root.Handle();
            if (!handle.IsNull()) {
                DiscardRestored(handle);
            }

            root.Reset();
        }

        return Out::Failure(error);
    };

    if (!CanMutate()) {
        return discardAll(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                        : ErrorCode::ShuttingDown);
    }

    if (auto allowed = CheckEditorButtonChange("Adding actors"); !allowed) {
        return discardAll(allowed.Error());
    }

    const ObjectHandle level = options.level.IsNull() ? persistentLevel_ : options.level;
    const LevelRecord* levelRecord = FindLevelRecord(level);
    if (levelRecord == nullptr) {
        return discardAll(ErrorCode::StaleHandle);
    }

    if (levelRecord->pendingDestroy) {
        return discardAll(ErrorCode::Destroyed);
    }

    // 미룬 것은 저장 상태 접점과 명단에 알리지 않는다. 알려야 하는 것과 함께 줄 수 없다.
    if (options.deferred && (options.fromLevel || options.spawnedPrefab != nullptr)) {
        return discardAll(ErrorCode::InvalidArgument);
    }

    // 레벨에 놓은 것의 연결은 레벨의 행이 갖는다(AdoptEntityLinks).
    if (!options.entityLinks.IsEmpty() &&
        (options.fromLevel || options.list != ActorAdoptList::Spawned)) {
        return discardAll(ErrorCode::InvalidArgument);
    }

    // 영속 목록은 레벨 저장 대상이다 — 실행 중 생성은 저장하지 않는다(Prefab 3.3절 9항).
    const bool spawned = options.list == ActorAdoptList::Spawned;
    if (!spawned && Kind() != WorldKind::Editor) {
        return discardAll(ErrorCode::Unsupported);
    }

    // --- 인자(바꾸지 않는다) ---
    if (actors.IsEmpty() || options.entityIds.Size() != actors.Size() || options.groups.IsEmpty() ||
        (!groupFailed.IsEmpty() && groupFailed.Size() != options.groups.Size())) {
        return discardAll(ErrorCode::InvalidArgument);
    }

    usize grouped = 0;
    for (const ActorAdoptGroup& group : options.groups) {
        if (group.actorCount == 0 || (group.ledgerEntry != 0 && ledgerRelease_ == nullptr) ||
            (group.ledgerEntry == 0 && group.ledgerInstance != 0) ||
            (group.transformMode != ActorAdoptTransform::None && !group.transform.IsValid())) {
            return discardAll(ErrorCode::InvalidArgument);
        }

        grouped += group.actorCount;
        // 소유자·원인은 이 World의 살아 있는 Actor다(SpawnActorDeferred와 같다).
        for (const ObjectHandle target : {group.owner, group.instigator}) {
            if (target.IsNull()) {
                continue;
            }

            const ActorRecord* linked = FindActorRecord(target);
            if (linked == nullptr) {
                return discardAll(ErrorCode::StaleHandle);
            }

            if (linked->state == ActorState::PendingDestroy) {
                return discardAll(ErrorCode::Destroyed);
            }
        }

        if (!group.attachParent.IsNull() && !IsLiveSceneComponent(group.attachParent)) {
            return discardAll(ErrorCode::StaleHandle);
        }

        // 막힌 자리를 보는 것은 게임이 새로 놓는 구간뿐이다(Docs/Design/PhysicsModule 5.7절).
        const bool settles = group.spawnCollision != SpawnCollisionMethod::AlwaysSpawn;
        const bool chosen = settles && group.spawnCollision != SpawnCollisionMethod::Default;
        if ((settles && (options.deferred || options.fromLevel || !spawned)) ||
            (chosen && !group.attachParent.IsNull())) {
            return discardAll(ErrorCode::InvalidArgument);
        }
    }

    if (grouped != actors.Size()) {
        return discardAll(ErrorCode::InvalidArgument);
    }

    if (!options.standsFor.IsEmpty() && (options.standsFor.Size() != actors.Size() || !spawned ||
                                         levelRecord->instanceGuid != Guid{})) {
        return discardAll(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < options.standsFor.Size(); ++index) {
        const Guid& entity = options.standsFor[index];
        for (usize other = 0; entity != Guid{} && other < actors.Size(); ++other) {
            if (options.entityIds[other] == entity ||
                (other < index && options.standsFor[other] == entity)) {
                return discardAll(ErrorCode::InvalidArgument);
            }
        }
    }

    // 앵커 frame: 비거나 Actor마다 하나, 항등이 아니면 유효한 성분 값이고 None 구간에는 둘 수
    // 없다(쓸 곳 없는 frame을 조용히 버리지 않는다 — Docs/Design/Prefab 15.27절).
    if (!options.rootFrames.IsEmpty()) {
        if (options.rootFrames.Size() != actors.Size()) {
            return discardAll(ErrorCode::InvalidArgument);
        }

        usize first = 0;
        for (const ActorAdoptGroup& group : options.groups) {
            for (usize index = first; index < first + group.actorCount; ++index) {
                const ComponentAnchorFrame& frame = options.rootFrames[index];
                if (!frame.identity && (group.transformMode == ActorAdoptTransform::None ||
                                        !frame.components.IsValid())) {
                    return discardAll(ErrorCode::InvalidArgument);
                }
            }

            first += group.actorCount;
        }
    }

    ObjectAccessScope scope(Access());
    Array<ObjectHandle> handles(allocator_);
    if (auto reserved = handles.TryReserve(actors.Size()); !reserved) {
        return discardAll(reserved.Error());
    }

    for (const RootRef<Object>& root : actors) {
        const ObjectHandle handle = root.Handle();
        if (handle.IsNull()) {
            return discardAll(ErrorCode::InvalidArgument);
        }

        if (!With<Actor>(handle, [](Actor&) noexcept {})) {
            return discardAll(ErrorCode::TypeMismatch);
        }

        (void)handles.TryPushBack(handle);
    }

    usize listSize = 0;
    (void)With<Level>(level, [&](Level& owner) noexcept {
        listSize = spawned ? owner.spawnedActors_.Size() : owner.actors_.Size();
    });

    detail::ActorBatch batch(allocator_);
    batch.level = level;
    batch.clustered = levelRecord->clustered;
    batch.spawned = spawned;
    batch.inspectMembership = true;
    batch.fromLevel = options.fromLevel;
    batch.received = options.received;
    batch.freshIds = options.freshIds;
    batch.prefab = options.prefabParts;
    batch.links = options.entityLinks;
    batch.entityIds = options.entityIds;
    batch.standsFor = options.standsFor;
    // 레벨 인스턴스 Level이면 entityIds(레벨 지역 값)를 레벨 편입과 같은 식으로 유도한다(14.7절).
    batch.instanceGuid = levelRecord->instanceGuid;
    batch.groups = options.groups;
    batch.rootFrames = options.rootFrames;
    batch.firstPosition = static_cast<uint32>(listSize);
    if (auto collected = CollectActorBatch(batch, handles.View()); !collected) {
        if (options.failureCause != nullptr && batch.bakeNotRepresentable) {
            *options.failureCause = ActorAdoptFailure::BakeNotRepresentable;
        }

        return discardAll(collected.Error());
    }

    if (auto allowed = RejectLevelScriptBatch(batch); !allowed) {
        return discardAll(allowed.Error());
    }

    if (auto checked = CheckPrefabAdoption(batch, options); !checked) {
        return discardAll(checked.Error());
    }

    // 앵커 표 항목은 목록에 붙이기 전(되돌릴 수 있는 단계)에 넣는다 — 새 키 삽입은 Reserve 뒤에도
    // 삭제 칸 정리(rehash)로 할당할 수 있다. 뒤 단계가 실패하면 지운다(Erase는 할당하지 않는다).
    // 객체 표지(anchored_)는 실패할 곳이 없는 값 쓰기 단계에서 세운다.
    usize anchorsInserted = 0;
    auto eraseAnchors = [&]() noexcept {
        for (usize index = 0; index < anchorsInserted; ++index) {
            EraseComponentAnchor(batch.components[batch.anchored[index].component].handle.slot);
        }

        anchorsInserted = 0;
    };
    for (const detail::BakedRoot& anchored : batch.anchored) {
        const ObjectHandle component = batch.components[anchored.component].handle;
        // 앵커를 먼저 세어 둔다 — frame 삽입이 실패해도 이 항목까지 지운다.
        auto inserted = componentAnchors_.InsertOrAssign(component.slot, anchored.relative);
        if (inserted) {
            ++anchorsInserted;
            if (anchored.frame != nullptr) {
                auto framed =
                    componentAnchorFrames_.InsertOrAssign(component.slot, *anchored.frame);
                if (!framed) {
                    eraseAnchors();
                    return discardAll(framed.Error());
                }
            }
        }

        if (!inserted) {
            eraseAnchors();
            return discardAll(inserted.Error());
        }
    }

    // --- Level 목록 끝에 붙인다(실패하면 붙인 것을 뗀다) ---
    usize appended = 0;
    auto detachAppended = [&]() noexcept {
        auto removed = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
            ObjectRefArray<Actor>& list = spawned ? owner.spawnedActors_ : owner.actors_;
            for (; appended > 0; --appended) {
                if (auto erased =
                        objects_.RemoveReferenceAt(Access(), level, list, list.Size() - 1);
                    !erased) {
                    return erased;
                }
            }

            return Result<void>::Success();
        });
        if (!removed) {
            platform::Fatal("Actor adoption could not undo its Level list append");
        }
    };

    auto added = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        ObjectRefArray<Actor>& list = spawned ? owner.spawnedActors_ : owner.actors_;
        for (const ObjectHandle handle : handles) {
            if (auto pushed = objects_.AddReference(Access(), level, list, handle); !pushed) {
                return pushed;
            }

            ++appended;
        }

        return Result<void>::Success();
    });
    if (!added) {
        detachAppended();
        eraseAnchors();
        return discardAll(added.Error());
    }

    // --- 장부·타입 규칙(실패하면 되돌린다) ---
    if (auto recorded = RecordActorBatch(batch); !recorded) {
        detachAppended();
        eraseAnchors();
        return discardAll(recorded.Error());
    }

    // --- 구간 값 쓰기(아직 등록 전이라 hook이 없다 — 12.6절) ---
    usize first = 0;
    for (const ActorAdoptGroup& group : options.groups) {
        for (usize index = first; index < first + group.actorCount; ++index) {
            const ObjectHandle handle = batch.actors[index].handle;
            if (ActorRecord* record = FindActorRecord(handle)) {
                record->ledgerEntry = group.ledgerEntry;
                record->ledgerInstance = group.ledgerInstance;
            }

            // 저장 값 entityGuid는 레벨 지역 Entity ID다(본문 편입과 같다 — MakeEntityRef·Resolve가
            // 같은 Level에서 저장 값을 쓰고 레벨 인스턴스면 World가 유도한다,
            // Prefab 12.4절·14.7절). 레벨 인스턴스가 아닌 Level은 World 안 ID와
            // 같다(SpawnActorDeferred의 불변식).
            const Guid entityId = options.entityIds[index];
            (void)With<Actor>(handle,
                              [entityId](Actor& value) noexcept { value.entityGuid_ = entityId; });

            if (!group.owner.IsNull() || !group.instigator.IsNull()) {
                (void)With<Actor>(handle, [&group](Actor& value) noexcept {
                    value.LinkOwnership(group.owner, group.instigator);
                });
            }
        }

        first += group.actorCount;
    }

    for (const detail::BakedRoot& baked : batch.baked) {
        (void)With<SceneComponent>(
            batch.components[baked.component].handle,
            [&baked](SceneComponent& value) noexcept { value.relative_ = baked.relative; });
    }

    // 앵커 표지(표 항목은 목록에 붙이기 전에 넣었다).
    for (const detail::BakedRoot& anchored : batch.anchored) {
        const ObjectHandle component = batch.components[anchored.component].handle;
        (void)With<SceneComponent>(component, [](SceneComponent& value) noexcept {
            value.anchored_ = true;
            value.worldDirty_ = true;
        });
    }

    for (const detail::BatchComponent& component : batch.components) {
        if (component.groupParent) {
            (void)With<SceneComponent>(
                component.handle, [&component](SceneComponent& value) noexcept {
                    value.attachParent_ = WeakObjectRef<SceneComponent>(component.parent);
                    value.attachSocket_.Clear();
                });
        }
    }

    // Level 간선이 소유를 넘겨받았다.
    for (RootRef<Object>& root : actors) {
        root.Reset();
    }

    // hook보다 먼저 알린다. hook 안에서 World를 담아도 이 인스턴스가 빠지지 않는다.
    if (options.spawnedPrefab != nullptr) {
        NotifyPrefabSpawned(*options.spawnedPrefab);
    }

    RecordStandIns(batch);
    // 아직 시작하지 않은 것이라 알리지 않는다. hook이 채운 값을 본다.
    FillEntityLinksOf(batch);

    ActorAdoption report;
    report.actors = static_cast<uint32>(batch.actors.Size());
    if (options.deferred) {
        RebuildActorBatchGraph(batch);
        for (uint8& failed : groupFailed) {
            failed = 0;
        }

        return Out::Success(report);
    }

    report.failedGroups = FinishActorBatch(batch, groupFailed);
    if (options.failureCause != nullptr && batch.spawnBlocked) {
        *options.failureCause = ActorAdoptFailure::SpawnBlocked;
    }

    return Out::Success(report);
}

Result<void> World::CollectActorGroups(detail::ActorBatch& batch) noexcept {
    // 부착 부모는 같은 구간 안이어야 한다(구간이 원자 단위 — 다른 인스턴스의 Component에 붙으면
    // 한 구간의 실패가 다른 구간의 계층을 깨뜨린다).
    {
        usize first = 0;
        for (const ActorAdoptGroup& group : batch.groups) {
            for (usize index = first; index < first + group.actorCount; ++index) {
                const detail::BatchActor& actor = batch.actors[index];
                for (usize at = 0; at < actor.componentCount; ++at) {
                    const detail::BatchComponent& component =
                        batch.components[actor.firstComponent + at];
                    if (component.parent.IsNull()) {
                        continue;
                    }

                    const uint32* parent = batch.componentIndex.Find(component.parent.slot);
                    if (parent == nullptr) {
                        continue;
                    }

                    const uint32* owner =
                        batch.actorSlots.Find(batch.components[*parent].actor.slot);
                    if (owner == nullptr || *owner < first || *owner >= first + group.actorCount) {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }
                }
            }

            first += group.actorCount;
        }
    }

    usize first = 0;
    for (const ActorAdoptGroup& group : batch.groups) {
        usize topRoots = 0;
        uint32 topActor = 0;
        for (usize index = first; index < first + group.actorCount; ++index) {
            const detail::BatchActor& actor = batch.actors[index];
            if (actor.root.IsNull()) {
                continue;
            }

            // root가 components 밖이면(정리가 비운다) 최상위 root가 없다.
            const uint32* found = batch.componentIndex.Find(actor.root.slot);
            if (found == nullptr || batch.components[*found].handle != actor.root) {
                continue;
            }

            detail::BatchComponent& root = batch.components[*found];
            if (!root.scene || !root.parent.IsNull()) {
                continue;
            }

            ++topRoots;
            topActor = static_cast<uint32>(index);
            // 이 Actor의 앵커 frame이다(항등이면 null — 15.27절).
            const ComponentAnchorFrame* frame =
                batch.rootFrames.IsEmpty() || batch.rootFrames[index].identity
                    ? nullptr
                    : &batch.rootFrames[index];
            if (group.transformMode == ActorAdoptTransform::Anchor) {
                detail::BakedRoot entry;
                entry.component = *found;
                entry.relative = group.transform;
                entry.frame = frame;
                if (auto pushed = batch.anchored.TryPushBack(entry); !pushed) {
                    return pushed;
                }
            }

            if (group.transformMode == ActorAdoptTransform::Bake) {
                auto relative = With<SceneComponent>(
                    root.handle, [](SceneComponent& value) noexcept { return value.relative_; });
                if (!relative) {
                    return Result<void>::Failure(relative.Error());
                }

                // 합성이 표현되지 않으면(shear — Transform.h) 변경 없이 실패한다(Prefab 3.10절).
                // 앵커 frame이 있으면 그 행렬을 사이에 넣는다(공용 판정 — 편집기 저장의 중첩
                // shear 검사와 같은 함수, 15.27절·15.29.3절).
                auto baked = BakeAnchoredRelative(relative.Value(), frame, group.transform);
                if (!baked) {
                    batch.bakeNotRepresentable = true;
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }

                detail::BakedRoot entry;
                entry.component = *found;
                entry.relative = baked.Value();
                if (auto pushed = batch.baked.TryPushBack(entry); !pushed) {
                    return pushed;
                }
            }

            if (!group.attachParent.IsNull()) {
                auto parentStatic =
                    With<SceneComponent>(group.attachParent, [](SceneComponent& value) noexcept {
                        return value.mobility_ == ComponentMobility::Static;
                    });
                if (!parentStatic) {
                    return Result<void>::Failure(ErrorCode::StaleHandle);
                }

                // UE AttachToComponent의 Mobility 규칙이다 — 저장물 손상 처리(끊기)와 달리 호출자
                // 인자라 거부한다.
                if (root.staticMobility && !parentStatic.Value()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                root.parent = group.attachParent;
                root.externalParent = true;
                root.groupParent = true;
            }
        }

        if (group.spawnCollision != SpawnCollisionMethod::AlwaysSpawn) {
            // 여럿 가운데 하나만 밀면 서로의 배치가 깨진다. 붙는 것은 부모가 자리를 정한다.
            const bool settles = topRoots == 1 && group.attachParent.IsNull();
            if (!settles && group.spawnCollision != SpawnCollisionMethod::Default) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const usize at = static_cast<usize>(&group - batch.groups.Data());
            while (settles && batch.settling.Size() <= at) {
                if (auto added = batch.settling.TryPushBack(detail::ActorBatch::NothingToSettle);
                    !added) {
                    return added;
                }
            }

            if (settles) {
                batch.settling[at] = topActor;
            }
        }

        first += group.actorCount;
    }

    return Result<void>::Success();
}

bool World::FinishActorGroup(detail::ActorBatch& batch, usize group, usize first,
                             usize count) noexcept {
    // 묶음 하나가 한 활성 전환 범위다: hook이 낸 지연 변경은 묶음이 끝난 뒤 적용한다(아직 켜지 않은
    // 형제의 생성 중 Enable이 일반 Enable로 앞당겨지지 않게 — ScriptRuntime 12장 15절 b2d).
    ActivationScope activation(*this);
    // 실패하면 구간 전체를 정상 파괴 경로로 정리한다(공개된 객체 — 깨운 Actor는 OnDestroy를
    // 받는다).
    auto fail = [&]() noexcept {
        // 하나를 없애면 거기 딸린 것도 없어지므로 표시를 모두 먼저 한다.
        for (usize index = first; index < first + count; ++index) {
            if (ActorRecord* record = FindActorRecord(batch.actors[index].handle);
                record != nullptr && record->state != ActorState::PendingDestroy) {
                record->rolledBack = true;
            }
        }

        for (usize index = first; index < first + count; ++index) {
            const ObjectHandle actor = batch.actors[index].handle;
            ActorRecord* record = FindActorRecord(actor);
            if (record == nullptr || record->state == ActorState::PendingDestroy) {
                continue;
            }

            record->finishing = false;
            auto destroyed = DestroyActorFor(actor, EndPlayReason::Destroyed);
            (void)destroyed;
        }

        return false;
    };

    // 깨우기: 노드 순서로. 앞 Actor의 hook이 뒤 Actor를 파괴했거나 진행했으면 건너뛴다.
    for (usize index = first; index < first + count; ++index) {
        const ObjectHandle actor = batch.actors[index].handle;
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr || record->state != ActorState::Constructed || record->finishing) {
            continue;
        }

        if (!AwakenActor(actor)) {
            return fail();
        }
    }

    // 막힌 자리면 옮기거나 구간째 만들지 않는다(Docs/Design/PhysicsModule 5.7절). 루트 아래에 붙은
    // 다른 Actor의 body도 이제 모두 있다. 편집 World는 깨우지 않으므로 보지 않는다.
    if (group < batch.settling.Size() &&
        batch.settling[group] != detail::ActorBatch::NothingToSettle && RunsGameplayHooks()) {
        const ObjectHandle actor = batch.actors[batch.settling[group]].handle;
        const ActorRecord* record = FindActorRecord(actor);
        if (record != nullptr && record->state == ActorState::Constructed && record->finishing) {
            if (auto settled = SettleSpawnedActor(actor, batch.groups[group].spawnCollision);
                !settled) {
                batch.spawnBlocked = batch.spawnBlocked || settled.Error() == ErrorCode::NotFound;
                return fail();
            }
        }
    }

    // 켜기: 깨운 뒤 켜기를 기다리는 Actor(finishing·Constructed)만 — 노드 순서로. 생성 중 Enable의
    // 외부 통로 fault(EI3b1a)는 깨우기 실패처럼 묶음 실패다.
    for (usize index = first; index < first + count; ++index) {
        const ObjectHandle actor = batch.actors[index].handle;
        const ActorRecord* record = FindActorRecord(actor);
        if (record != nullptr && record->finishing && record->state == ActorState::Constructed &&
            !ActivateActor(actor)) {
            return fail();
        }
    }

    return true;
}

Result<void> World::PrepareActorCluster(ConstructionContext& transaction, ObjectHandle level,
                                        Span<const ObjectHandle> nodes) const noexcept {
    const ObjectHandle target = level.IsNull() ? persistentLevel_ : level;
    const LevelRecord* record = FindLevelRecord(target);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!record->clustered) {
        return Result<void>::Success();
    }

    // 소속이 된 Actor다(그 아래 객체만 따라 들어간다 — JoinLevelCluster·Spawn과 같다).
    HashSet<ObjectHandle> members(allocator_);
    for (const ObjectHandle node : nodes) {
        // 건너뛴 노드(skipUnknownTypes) 자리는 null이다.
        if (node.IsNull()) {
            continue;
        }

        auto summary = transaction.DescribeOuter(node);
        if (!summary) {
            return Result<void>::Failure(summary.Error());
        }

        if (summary.Value().isOutermost) {
            auto type = transaction.AcquireType(node);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (!type.Value().IsNativeA(NativeTypeKey<Actor>())) {
                continue;
            }

            if (auto joined = transaction.JoinCluster(node, target); !joined) {
                return joined;
            }

            if (JoinsCluster(transaction, node)) {
                if (auto added = members.Add(node); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            continue;
        }

        // 소속 Actor의 Component만 가입한다(SpawnActor·AddComponent와 같다). Component가 아닌
        // Inner는 실행 중 파괴(DestroyActorNow — Actor·Component만 파괴 요청)가 놓지 않으므로
        // 소속이 되면 Level이 내려갈 때까지 남는다.
        if (!members.Contains(summary.Value().outermost)) {
            continue;
        }

        auto componentType = transaction.AcquireType(node);
        if (!componentType) {
            return Result<void>::Failure(componentType.Error());
        }

        if (!componentType.Value().IsNativeA(NativeTypeKey<Component>())) {
            continue;
        }

        if (auto joined = transaction.JoinCluster(node, target); !joined) {
            return joined;
        }
    }

    return Result<void>::Success();
}

// --- 외부 장부 칸(12.2.3절) ---

Result<void> World::BindActorLedger(ActorLedgerRelease release, void* user) noexcept {
    if (state_ == WorldState::TearingDown || state_ == WorldState::Destroyed) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    // Subsystem Initialize 구간 자체는 된다(그 안의 더 깊은 hook은 Busy — 12.2.3절).
    if (hookDepth_ != 0 && hookDepth_ != subsystemInitHookDepth_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (release == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (ledgerRelease_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ledgerRelease_ = release;
    ledgerUser_ = user;
    return Result<void>::Success();
}

void World::UnbindActorLedger() noexcept {
    if (ledgerRelease_ == nullptr) {
        return;
    }

    for (ActorRecord& record : actors_) {
        record.ledgerEntry = 0;
        record.ledgerInstance = 0;
    }

    // 재생성 자리가 쥔 칸도 풀린 장부의 것이다(놓을 때 release하지 않는다 — 32.75절 c6a-D2).
    for (RegenerationSlot& slot : regenerationSlots_) {
        slot.ledgerEntry = 0;
        slot.ledgerInstance = 0;
    }

    ledgerRelease_ = nullptr;
    ledgerUser_ = nullptr;
}

uint32 World::GetActorLedgerEntry(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr ? record->ledgerEntry : 0;
}

uint32 World::GetActorLedgerInstance(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr ? record->ledgerInstance : 0;
}

} // namespace rocks
