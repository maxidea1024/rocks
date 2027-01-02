#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>

namespace rocks {

// --- 파괴 ---

void World::ClearComponentFields(ObjectHandle actor, Actor& owner,
                                 ObjectHandle component) noexcept {
    if (component.IsNull()) {
        return;
    }

    // null 대입은 대상 검증·장벽이 없고 Borrow를 쥔 Alive owner면 실패하지 않는다. owner가 이미
    // 파괴 요청됐으면(Destroyed) 그 Actor도 회수되므로 필드가 살릴 생존 경로가 없다. 그 밖의
    // 실패(encode 고정 중 Busy 등)는 필드가 파괴 대기 객체를 붙잡으므로 원인을 남긴다.
    Result<void> cleared = Result<void>::Success();
    if (owner.rootComponent_.Handle() == component) {
        cleared = objects_.SetReference(Access(), actor, owner.rootComponent_, ObjectHandle{});
        if (cleared) {
            OnActorRootChanged(actor, component, {});
        }
    }

    if (cleared) {
        auto subobject = objects_.ClearSubobjectField(Access(), actor, component);
        cleared = subobject ? Result<void>::Success() : Result<void>::Failure(subobject.Error());
    }

    if (!cleared && cleared.Error() != ErrorCode::Destroyed) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Could not clear the actor fields of a destroyed component (slot {Actor} -> "
                     "slot {Component}): {Error} ({Code})",
                     actor.slot, component.slot, ErrorCodeName(cleared.Error()),
                     DiagComponentFieldClearFailed);
    }
}

void World::CloseToChildren(ObjectHandle component) noexcept {
    (void)With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { scene.closedToChildren_ = true; });
}

ObjectHandle World::SurvivingAncestor(ObjectHandle component) noexcept {
    ObjectHandle current = component;
    for (;;) {
        // 순환은 LinkParent가 막는다.
        auto parent = With<SceneComponent>(
            current, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        if (!parent || parent.Value().IsNull()) {
            return ObjectHandle{};
        }

        current = parent.Value();
        auto survives = With<SceneComponent>(current, [this](SceneComponent& scene) noexcept {
            const ActorRecord* owner = FindActorRecord(scene.GetOwner());
            return !scene.closedToChildren_ && scene.GetState() != ComponentState::PendingDestroy &&
                   owner != nullptr && owner->state != ActorState::PendingDestroy;
        });
        if (survives && survives.Value()) {
            return current;
        }
    }
}

void World::RehomeChildren(ObjectHandle component, ObjectHandle actor) noexcept {
    // World를 닫을 때는 모두 없어진다.
    if (state_ == WorldState::TearingDown) {
        return;
    }

    CloseToChildren(component);
    ObjectHandle newParent;
    bool searched = false;
    // 하나를 옮기면 목록이 줄고, 이동 통지를 받은 코드가 다른 자식도 떼거나 없앨 수 있다. 새로
    // 붙지는 못하므로 옮길 것이 없을 때까지 다시 훑으면 반드시 끝난다.
    for (usize index = 0;;) {
        auto next = With<SceneComponent>(component, [index](SceneComponent& scene) noexcept {
            return index < scene.Children().Size() ? scene.Children()[index] : ObjectHandle{};
        });
        if (!next || next.Value().IsNull()) {
            return;
        }

        const ObjectHandle child = next.Value();
        auto owner =
            With<Component>(child, [](Component& value) noexcept { return value.GetOwner(); });
        // World API 밖에서 파괴돼 빌릴 수 없으면 옮길 것도 없다.
        if (!owner || owner.Value() == actor) {
            ++index;
            continue;
        }

        if (!searched) {
            searched = true;
            newParent = SurvivingAncestor(component);
        }

        // 옮긴 자식은 목록에서 반드시 빠진다. 자식의 부모가 이 component가 아니면(장부 어긋남)
        // 그대로 두고 지나간다.
        bool placed = false;
        auto left = With<SceneComponent>(
            child, [component, newParent, &placed](SceneComponent& scene) noexcept {
                const bool mine = scene.Parent() == component;
                placed = scene.partMovedByServer_;
                if (mine) {
                    scene.LeaveDestroyedParent(newParent);
                }

                return mine;
            });
        // 받은 Actor의 루트나 배치를 받는 component면 받은 배치를 다시 써야 한다.
        if (left && left.Value() && (placed || RootOf(owner.Value()) == child)) {
            NoteRerooted(owner.Value());
        }

        index = left && left.Value() ? 0 : index + 1;
    }
}

void World::DestroyComponentNow(ObjectHandle actor, ObjectHandle component,
                                bool ownerDestroyed) noexcept {
    if (!ownerDestroyed) {
        NoticeAnnouncedActor(ActorNoticeKind::ComponentRemoving, actor, component);
        EnableComponent(component, false);
        // 외부 통로 Destroy(파생) → C++ OnDestroy(기반) 순이다(EI3b1a).
        RunComponentDestroyHooks(component);
        // 등록을 풀기 전에 옮긴다. socket의 자리는 등록된 동안만 맞다.
        RehomeChildren(component, ObjectHandle{});
    }

    UnregisterTickFunctions(component);
    auto unregistering = With<Component>(component, [this](Component& value) noexcept {
        const bool registered = value.registered_;
        value.registered_ = false;
        UnregisterTicks(value.ticks_);
        // 시스템 상태는 OnUnregister 전에 역순으로 지운다(23.2절).
        if (registered) {
            DestroySystemStates(value);
        }

        value.dirtySystemStates_ = 0;
        value.systemStateQueued_ = false;
        return registered;
    });
    if (unregistering && unregistering.Value()) {
        auto called =
            With<Component>(component, [](Component& value) noexcept { value.OnUnregister(); });
        (void)called;
    }

    // 계층 분리는 등록 여부·파생 재정의와 무관하게 엔진이 한다.
    auto detachedScene = With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { scene.DetachForDestroy(); });
    (void)detachedScene;

    // 대표였다면 비운다(강한 참조가 파괴된 객체의 저장소를 붙잡지 않게 — 좀비 방지). 소유 Actor도
    // 정리 중이면 목록 간선은 Actor 정리 끝에 한 번에 비운다(O(n) 회피).
    auto detached = With<Actor>(actor, [&](Actor& owner) noexcept {
        ClearComponentFields(actor, owner, component);
        if (ownerDestroyed) {
            return Result<void>::Success();
        }

        return objects_.RemoveReference(Access(), actor, owner.components_, component);
    });
    // 소유 Actor가 우회 파괴되어 Borrow로 읽을 수 없어도 정리 중(ownerDestroyed)이면 센다.
    if ((detached || ownerDestroyed) && componentCount_ != 0) {
        --componentCount_;
    }

    if (!ownerDestroyed) {
        if (ActorRecord* record = FindActorRecord(actor)) {
            const usize at = record->components.Find(component);
            if (at != Array<ObjectHandle>::NotFound) {
                auto removed = record->components.TryRemoveAt(at);
                (void)removed;
                RefreshNetBundle(*record);
            }
        }
    }

    // Object::Destroy로 우회 파괴되어 접근할 수 없는 Component도 회수 요청은 그대로 한다. 그 전에
    // 색인에서 빼 복구가 World의 요청을 우회 파괴로 보지 않게 한다(사본 Tick 등록도 해제 — 우회
    // 파괴된 Component는 ticks_를 읽을 수 없다).
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    const bool discard =
        entry != nullptr && entry->component == component && entry->discardOnDestroy;
    ForgetComponent(component);
    RequestDestroyOwned(component);
    if (discard) {
        DiscardOwnedNames(component);
    }
    gcPending_ = true;
    destroyedDuringCycle_ = true;
}

void World::DestroyActorNow(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return;
    }

    const EndPlayReason reason = record->endReason;
    NotePlacedNetActorEnding(*record);
    // Actor 관찰자에 끝을 알린다(44.13절). 표지를 먼저 내려 그 뒤의 정리(Component 하나하나)는 따로
    // 알리지 않는다.
    const bool announced = record->startAnnounced || record->placementAnnounced;
    const auto announceEnd = [&]() noexcept {
        if (announced) {
            NotifyActorObservers(ActorNotice{ActorNoticeKind::Ended, actor, ObjectHandle{}});
        }
    };
    if (announced) {
        record->startAnnounced = false;
        record->placementAnnounced = false;
        NotifyActorObservers(ActorNotice{ActorNoticeKind::Ending, actor, ObjectHandle{}});
        record = FindActorRecord(actor);
        if (record == nullptr) {
            announceEnd();
            return;
        }
    }

    // 0) 프레임워크 EndPlay(UE Destroyed·EndPlay의 엔진 부분 — 17.8절). PreAwake가 성공한 Actor만.
    if (record->frameworkAwake) {
        record->frameworkAwake = false;
        auto ended = With<Actor>(
            actor, [reason](Actor& value) noexcept { value.OnFrameworkEndPlay(reason); });
        (void)ended;
        record = FindActorRecord(actor);
        if (record == nullptr) {
            announceEnd();
            return;
        }
    }

    // 1) 비활성화: Component(역순) -> Actor.
    if (record->enabledApplied) {
        EnableActor(actor, false);
    }

    // Component는 Actor 레코드의 목록으로 찾는다(Actor가 World API 밖에서 파괴돼 Borrow로 목록을
    // 읽을 수 없어도 빠짐없이 — 13.3절).
    auto recordedCount = [this, actor]() noexcept -> usize {
        const ActorRecord* found = FindActorRecord(actor);
        return found != nullptr ? found->components.Size() : 0;
    };
    auto recordedAt = [this, actor](usize index) noexcept -> ObjectHandle {
        const ActorRecord* found = FindActorRecord(actor);
        return found != nullptr && index < found->components.Size() ? found->components[index]
                                                                    : ObjectHandle{};
    };

    // 2) OnDestroy: Component(역순) -> Actor. OnAwake가 성공한 객체만 받는다.
    for (usize index = recordedCount(); index > 0; --index) {
        const ObjectHandle component = recordedAt(index - 1);
        if (component.IsNull()) {
            continue;
        }

        // Actor와 함께 정리되면 Actor 이유가 Component에 적혀 있다(먼저 단독 파괴된 것은 그
        // 이유). 외부 통로 Destroy(파생) → C++ OnDestroy(기반) 순이다(EI3b1a).
        RunComponentDestroyHooks(component);
    }

    // Actor도 외부 통로 Destroy가 C++ OnDestroy 앞이다. 통로 Awake가 끝난 Actor만 받는다.
    record = FindActorRecord(actor);
    if (record != nullptr && record->externalAwake) {
        record->externalAwake = false;
        const RuntimeExternalInstanceOps* ops = nullptr;
        auto read = With<Actor>(actor, [&](Actor& value) noexcept {
            ops = ExternalLifecycleOf(value, ExternalLifecycleHook::Destroy);
        });
        if (read && ops != nullptr) {
            ExternalLifecycleCall call = ExternalCall(ExternalLifecycleHook::Destroy);
            call.endReason = ToExternalEndReason(reason);
            (void)RunExternalLifecycle(actor, *ops, call);
        }
    }

    record = FindActorRecord(actor);
    if (record != nullptr && record->awake) {
        record->awake = false;
        auto called =
            With<Actor>(actor, [reason](Actor& value) noexcept { value.OnDestroy(reason); });
        (void)called;
    }

    announceEnd();

    // 여기 붙어 있던 다른 Actor를 월드 자리에 남긴다(ERD210). 끝 hook을 모두 부른 뒤라 그 hook은
    // 붙은 것을 찾을 수 있다. component를 하나라도 정리하면 그 아래의 월드 자리를 알 수 없으므로
    // 먼저 한다.
    for (usize index = recordedCount(); index > 0; --index) {
        CloseToChildren(recordedAt(index - 1));
    }

    for (usize index = recordedCount(); index > 0; --index) {
        if (const ObjectHandle component = recordedAt(index - 1); !component.IsNull()) {
            RehomeChildren(component, actor);
        }
    }

    // Component 등록 해제 hook(17.8절 — UE UnregisterAllComponents의 Super 전 부분). 등록 hook을
    // 받은 Actor만.
    record = FindActorRecord(actor);
    if (record != nullptr && record->componentsRegistered) {
        record->componentsRegistered = false;
        auto unregisteringHook = With<Actor>(
            actor, [](Actor& value) noexcept { value.OnFrameworkComponentsUnregistering(); });
        (void)unregisteringHook;
    }

    // 3) Component 등록 해제·회수 요청(역순). 파괴 대기 Actor에는 Component를 추가할 수 없으므로
    // 목록은
    //    더 늘지 않는다. 간선은 끝에 한 번에 비운다.
    for (usize index = recordedCount(); index > 0; --index) {
        const ObjectHandle component = recordedAt(index - 1);
        if (!component.IsNull()) {
            DestroyComponentNow(actor, component, true);
        }
    }

    if (ActorRecord* found = FindActorRecord(actor)) {
        found->components.Clear();
    }

    auto cleared = With<Actor>(actor, [&](Actor& owner) noexcept {
        ClearComponentFields(actor, owner, owner.rootComponent_.Handle());
        return objects_.ClearReferences(Access(), actor, owner.components_);
    });
    (void)cleared;

    // 4) Level 간선 제거·회수 요청·레코드 제거. Level 전체가 정리 중이면 간선은 Level 회수 때
    // 비운다.
    record = FindActorRecord(actor);
    if (record == nullptr) {
        return;
    }

    UnregisterTicks(record->ticks);
    ForgetTickDeclarations(actor);
    const ObjectHandle level = record->level;
    LevelRecord* levelRecord = FindLevelRecord(level);
    if (levelRecord != nullptr) {
        if (!levelRecord->pendingDestroy && state_ != WorldState::TearingDown) {
            DetachFromLevel(level, *record);
        }

        if (levelRecord->actorCount != 0) {
            --levelRecord->actorCount;
        }

        if (levelRecord->worldSettings == actor) {
            levelRecord->worldSettings = {};
        }

        // 간선은 파괴 요청 때 끊었다(LevelScript 11.4절) — 남아 있으면 레코드만 비운다.
        if (levelRecord->levelScript == actor) {
            levelRecord->levelScript = {};
        }
    }

    const bool discard = record->discardOnDestroy;
    RequestDestroyOwned(actor);
    if (discard) {
        DiscardOwnedNames(actor);
    }

    // 파괴 요청을 거치지 않은 정리(World API 밖 파괴·종료)도 Entity 색인에서 뺀다.
    if (ActorRecord* forgotten = FindActorRecord(actor)) {
        placedRevision_ += forgotten->fromLevel ? 1 : 0;
        ForgetEntityId(*forgotten);
        LeavePrefabInstance(*forgotten);
        KeepReplicationForRegeneration(*forgotten);
        DropPlacedNetActor(*forgotten);
        // 재생성 중이면 RemapEntityLinks가 새 Actor로 옮긴다.
        if (!IsActorBeingRegenerated(actor)) {
            entityLinks_.RemoveOf(actor);
            ForgetStandIns(actor);
        }

        // 열린 재생성 자리를 채운 새 Actor가 지워지면(버림·생성 끝 실패) 그 Actor는 목록에서 다시
        // 빠진다 — 자리를 채우지 않음으로 되돌려 끼울 번호·기준 번호가 빠진 자리로
        // 센다(ScriptRuntime 32장 32.77절 c6a3-D1).
        UnfillRegenerationSlot(actor);
    }

    const SlotHandle slot = *actorIndex_.Find(actor.slot);
    const ActorRecord* finished = actors_.Find(slot);
    const uint32 ledgerEntry = finished != nullptr ? finished->ledgerEntry : 0;
    const uint32 ledgerInstance = finished != nullptr ? finished->ledgerInstance : 0;
    actorIndex_.Erase(actor.slot);
    componentNameCounters_.Erase(actor.slot);
    auto removed = actors_.TryRemove(slot);
    (void)removed;
    ++destroyedTotal_;
    gcPending_ = true;
    destroyedDuringCycle_ = true;
    // 외부 장부 통지(Docs/Design/Prefab 12.2.3절 — 레코드를 지운 뒤 한 번).
    if (ledgerEntry != 0 && ledgerRelease_ != nullptr) {
        ledgerRelease_(actor, ledgerEntry, ledgerInstance, ledgerUser_);
    }
}

void World::FlushDestroyRound() noexcept {
    // 정리 round 하나가 스크립트 단계다(7.4절 ERD104): Disable·Destroy hook이 낸 활성 전환은 round
    // 경계에 적용하고, 파괴는 다음 round 몫이 된다(종료 정리 중이면 끝에 버린다).
    ChangeWindow window(*this);
    // 정리 hook이 다른 파괴를 요청할 수 있다. 이 round는 시작 때 있던 항목만 처리하고, 처리 중
    // 추가된 항목은 다음 round로 넘긴다(Docs/Design/EngineRuntime 7.4절 ERD102 — round 경계).
    const usize components = destroyComponents_.Size();
    const usize actors = destroyActors_.Size();
    for (usize index = 0; index < components; ++index) {
        const ObjectHandle component = destroyComponents_[index];
        auto owner =
            With<Component>(component, [](Component& value) noexcept { return value.owner_; });
        if (owner) {
            // 소유 Actor도 파괴 대기면 Actor 정리에서 함께 처리한다.
            const ActorRecord* record = FindActorRecord(owner.Value());
            if (record == nullptr || record->state != ActorState::PendingDestroy) {
                DestroyComponentNow(owner.Value(), component, false);
            }

            continue;
        }

        // World API 밖에서 파괴되어 접근할 수 없으면 Component 색인으로 소유 Actor를 찾아
        // 간선과 Tick 등록만 정리한다(Actor를 훑지 않는다). 색인에 없으면 이미 정리됐다(중복
        // 항목).
        const ComponentRecord* entry = componentRecords_.Find(component.slot);
        if (entry == nullptr || entry->component != component) {
            continue;
        }

        const ObjectHandle actor = entry->actor;
        const ActorRecord* ownerRecord = FindActorRecord(actor);
        if (ownerRecord != nullptr && ownerRecord->state == ActorState::PendingDestroy) {
            // 소유 Actor 정리가 레코드의 목록으로 함께 정리한다.
            continue;
        }

        NoticeAnnouncedActor(ActorNoticeKind::ComponentRemoving, actor, component);
        ForgetComponent(component);
        // 대표였다면 함께 비운다(우회 파괴된 객체를 root가 붙잡아 좀비로 남지 않게).
        auto detached = With<Actor>(actor, [&](Actor& value) noexcept {
            ClearComponentFields(actor, value, component);
            return objects_.RemoveReference(Access(), actor, value.components_, component);
        });
        if (detached && componentCount_ != 0) {
            --componentCount_;
        }

        if (ActorRecord* owner = FindActorRecord(actor)) {
            const usize at = owner->components.Find(component);
            if (at != Array<ObjectHandle>::NotFound) {
                auto removed = owner->components.TryRemoveAt(at);
                (void)removed;
                RefreshNetBundle(*owner);
            }
        }
    }

    // 앞의 components개를 뗀다(뒤에 더해진 항목은 요청 순서대로 남는다). 줄이기만 하므로 실패하지
    // 않는다.
    if (auto removed = destroyComponents_.TryRemoveAt(0, components); !removed) {
        platform::Fatal("World could not drop processed Component destroy requests");
    }

    for (usize index = 0; index < actors; ++index) {
        DestroyActorNow(destroyActors_[index]);
    }

    if (auto removed = destroyActors_.TryRemoveAt(0, actors); !removed) {
        platform::Fatal("World could not drop processed Actor destroy requests");
    }
}

void World::FlushDestroys() noexcept {
    HookScope hooks(*this);
    while (destroyComponents_.Size() != 0 || destroyActors_.Size() != 0) {
        FlushDestroyRound();
    }

    FinishLevelDestroys();
    // Tick이 넘긴 항목을 여기서 다 비웠으면 넘김이 끝난 것이다(Settle·EndPlay·Shutdown — 요약을
    // 지금 남긴다).
    NoteCarriedDestroys(true);
}

bool World::FlushDestroys(uint32& rounds) noexcept {
    HookScope hooks(*this);
    while (rounds != 0 && (destroyComponents_.Size() != 0 || destroyActors_.Size() != 0)) {
        FlushDestroyRound();
        --rounds;
    }

    // 넘기는 항목이 남아도 소속 Actor가 모두 정리된 Level은 회수한다.
    FinishLevelDestroys();
    return destroyComponents_.Size() == 0 && destroyActors_.Size() == 0;
}

void World::NoteCarriedDestroys(bool emptied) noexcept {
    if (!emptied) {
        ++deferredDestroyFrames_;
        if (destroyCarryFrames_++ == 0) {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Destroy cleanup used its {Rounds} rounds this frame; {Components} "
                         "Component and {Actors} Actor destroy requests carry over to the next "
                         "frame ({Code})",
                         MaxFrameDestroyRounds, destroyComponents_.Size(), destroyActors_.Size(),
                         DiagDestroyCleanupDeferred);
        }

        return;
    }

    if (destroyCarryFrames_ != 0) {
        LogContextScope context("World", Name());
        Log::Info(LogWorld,
                  "Destroy cleanup caught up after carrying requests over for {Frames} frames "
                  "({Code})",
                  destroyCarryFrames_, DiagDestroyCleanupDeferred);
        destroyCarryFrames_ = 0;
    }
}

Result<void> World::CheckSettle() const noexcept {
    if (inTick_ || hookDepth_ != 0 || scriptEntryDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    return Result<void>::Success();
}

Result<void> World::Settle() noexcept {
    if (auto entered = CheckSettle(); !entered) {
        return entered;
    }

    ObjectAccessScope scope(Access());
    for (uint32 pass = 0; pass < MaxSettlePasses; ++pass) {
        // Tick과 같은 순서다: 편집 효과(Tick 시작) -> 우회 파괴 복구 -> 시스템 상태 다시 만들기 ->
        // 파괴 정리(빈 Level 회수 포함). 지우는 것을 대신해 보이기로 한 것이 늦으면 둘 다 없는
        // 장면이 나간다.
        FlushDeferredEditEffects();
        // 진입 밖에서 남은(넘긴) 지연 변경도 적용한다(7.4절 ERD104).
        ApplyDeferredChangesAtBoundary();
        (void)RepairBypassedObjects();
        FlushSystemStateUpdates();
        FlushDestroys();
        // 파괴 정리 hook이 World API 밖에서 또 파괴했을 수 있다(IsSettled는 Registry의 파괴
        // 요청 목록을 보지 않는다) — 복구할 것이 있었으면 다음 회차가 정리한다.
        const bool repaired = RepairBypassedObjects();
        if (!repaired && IsSettled()) {
            return Result<void>::Success();
        }
    }

    Log::Error(LogWorld,
               "World could not settle for save within {Passes} passes ({Effects} deferred edit "
               "effects (rescan: {Rescan}), {Actors} actor and {Components} component destroys, "
               "{Changes} deferred "
               "changes still pending); a hook keeps queuing work",
               MaxSettlePasses, pendingEditEffects_.Size(), rescanEditEffects_,
               destroyActors_.Size(), destroyComponents_.Size(), deferredChanges_.Size());
    return Result<void>::Failure(ErrorCode::Busy);
}

bool World::IsSettled() const noexcept {
    if (inTick_ || hookDepth_ != 0 || scriptEntryDepth_ != 0 || HasDeferredEditEffects() ||
        destroyActors_.Size() != 0 || destroyComponents_.Size() != 0 ||
        deferredChanges_.Size() != 0) {
        return false;
    }

    for (const LevelRecord& level : levels_) {
        if (level.pendingDestroy) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
