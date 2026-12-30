#include <Base/InitializerList.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>

namespace rocks {

// --- 스크립트 진입 안 변경 지연(Docs/Design/EngineRuntime 7.4절 ERD104) ---

void World::BeginScriptEntry() noexcept {
    ++scriptEntryDepth_;
}

void World::EndScriptEntry() noexcept {
    if (scriptEntryDepth_ == 0) {
        platform::Fatal("World::EndScriptEntry was called without a matching BeginScriptEntry");
    }

    // 창 밖 진입은 그 진입이 스크립트 단계다(C++이 부른 Spawn 안의 Awake 등).
    if (--scriptEntryDepth_ == 0 && changeWindowDepth_ == 0) {
        ApplyDeferredChangesAtBoundary();
    }

    RunAfterScriptCalls();
}

Result<void> World::DeferChange(ObjectHandle object, DeferredChangeKind kind, bool actor) noexcept {
    uint8* queued = nullptr;
    if (actor) {
        ActorRecord* record = FindActorRecord(object);
        queued = record != nullptr ? &record->changeQueued : nullptr;
    } else {
        ComponentRecord* entry = componentRecords_.Find(object.slot);
        queued = entry != nullptr && entry->component == object ? &entry->changeQueued : nullptr;
    }

    // 호출자가 검사를 마쳤다: 이 World의 Actor는 레코드가, world_가 이 World인 Component는 색인
    // 항목이 있다(RecordComponent·편입이 함께 넣는다).
    if (queued == nullptr) {
        platform::Fatal("World deferred a change for an object it has no record of");
    }

    // 같은 대상·같은 종류는 하나다(활성 전환은 적용 때의 원하는 값에 맞춘다).
    const uint8 bit = ChangeQueuedBit(kind);
    if ((*queued & bit) != 0) {
        return Result<void>::Success();
    }

    DeferredChange change;
    change.object = object;
    change.kind = kind;
    change.actor = actor;
    // 용량은 생성 경로가 확보했다(남은 항목이 이미 사라진 객체의 것이면 늘린다).
    if (auto pushed = deferredChanges_.TryPushBack(change); !pushed) {
        return pushed;
    }

    *queued |= bit;
    return Result<void>::Success();
}

Result<void> World::CollectRequestedDestroys(Array<ObjectHandle>& out) const noexcept {
    for (const Array<DeferredChange>* queue : {&applyingChanges_, &deferredChanges_}) {
        for (const DeferredChange& change : *queue) {
            if (!change.actor || change.kind != DeferredChangeKind::Destroy) {
                continue;
            }

            // 이미 적용했거나 다른 길로 끝난 것은 뺀다.
            const ActorRecord* record = FindActorRecord(change.object);
            if (record == nullptr || record->state == ActorState::PendingDestroy) {
                continue;
            }

            if (auto pushed = out.TryPushBack(change.object); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

bool World::ReserveDeferredChanges(usize objects) noexcept {
    // 객체 하나에 종류 둘이다. 적용 중 round와 다음 round가 함께 있을 수 있어 두 큐 모두 잡는다.
    const usize required = 2 * (actors_.Size() + componentCount_ + objects);
    if (!deferredChanges_.TryEnsureCapacity(required)) {
        return false;
    }

    // 적용 중에는 순회 중인 큐를 다시 할당하지 않는다(hook의 Spawn — 맞바꿀 때 모으는 쪽을 맞춘다).
    return changeApplying_ || applyingChanges_.TryEnsureCapacity(required);
}

void World::ApplyDeferredChangesAtBoundary() noexcept {
    // 적용 중이면 적용 루프가 다음 round로 처리한다(재귀 없음). 스크립트 진입 안이면 그 진입이
    // 끝날 때, 활성 전환 중이면 가장 바깥 전환이 끝날 때(ActivationScope), 종료 정리 중이면 끝에
    // 버린다.
    if (changeApplying_ || changeTerminationDepth_ != 0 || scriptEntryDepth_ != 0 ||
        changeWindowDepth_ != 0 || activationDepth_ != 0 || deferredChanges_.IsEmpty()) {
        return;
    }

    ApplyDeferredChanges();
}

void World::TakeDeferredChanges() noexcept {
    // 버퍼를 맞바꿔 두 큐의 확보 용량을 그대로 둔다.
    applyingChanges_.Clear();
    Array<DeferredChange> spare = Move(applyingChanges_);
    applyingChanges_ = Move(deferredChanges_);
    deferredChanges_ = Move(spare);
    // 비트를 지우고 이미 World에서 사라진 객체의 항목을 뺀다(넘긴 항목이 정리 뒤까지 남아 큐가 산
    // 객체 몫의 용량을 넘지 않게).
    usize kept = 0;
    for (usize index = 0; index < applyingChanges_.Size(); ++index) {
        const DeferredChange change = applyingChanges_[index];
        bool alive = false;
        if (change.actor) {
            if (ActorRecord* record = FindActorRecord(change.object)) {
                record->changeQueued = 0;
                alive = true;
            }
        } else if (ComponentRecord* entry = componentRecords_.Find(change.object.slot);
                   entry != nullptr && entry->component == change.object) {
            entry->changeQueued = 0;
            alive = true;
        }

        if (alive) {
            applyingChanges_[kept++] = change;
        }
    }

    if (kept < applyingChanges_.Size()) {
        if (auto trimmed = applyingChanges_.TryRemoveAt(kept, applyingChanges_.Size() - kept);
            !trimmed) {
            platform::Fatal("World could not drop deferred changes of removed objects");
        }
    }

    // 적용 중 Spawn이 잡은 용량은 지금 적용 중인 쪽 버퍼에 있다 — 새 모으는 쪽도 맞춘다(실패하면
    // 요청이 늘리며, 그 실패는 요청의 OutOfMemory다).
    (void)deferredChanges_.TryEnsureCapacity(applyingChanges_.Capacity());
}

void World::ApplyDeferredChange(const DeferredChange& change) noexcept {
    const bool enable = change.kind == DeferredChangeKind::Enable;
    Result<void> applied = Result<void>::Success();
    if (enable) {
        applied =
            change.actor ? ApplyActorEnabled(change.object) : ApplyComponentEnabled(change.object);
    } else {
        applied =
            change.actor ? DestroyActorByGame(change.object) : MarkComponentDestroy(change.object);
    }

    // 먼저 적용된 파괴로 대상이 이미 사라졌으면 할 일이 없다(정상 경합 — 파괴 대기 대상은 두 경로가
    // 성공으로 건너뛴다).
    if (applied || applied.Error() == ErrorCode::StaleHandle ||
        applied.Error() == ErrorCode::Destroyed) {
        return;
    }

    LogContextScope context("World", Name());
    Log::Warning(LogWorld,
                 "Deferred {Kind} of {Object} #{Slot} could not be applied: {Error} ({Code})",
                 enable ? "enable change" : "destroy", change.actor ? "Actor" : "Component",
                 change.object.slot, ErrorCodeName(applied.Error()), DiagDeferredChangeFailed);
}

void World::ApplyDeferredChanges() noexcept {
    ObjectAccessScope scope(Access());
    HookScope hooks(*this);
    changeApplying_ = true;
    // round마다 그 round 시작 때의 큐만 적용한다: 활성 전환 먼저, 파괴 나중(각각 요청 순 — SL
    // 5.1·5.4절). 적용 중 요청은 출처와 무관하게 다음 round 큐에 들어간다.
    for (uint32 round = 0; round < MaxChangeApplyRounds && !deferredChanges_.IsEmpty(); ++round) {
        TakeDeferredChanges();
        // 적용 중에는 아무도 이 큐를 바꾸지 않지만(Reserve·Drop이 건너뛴다) 원소를 복사해 쓴다.
        for (usize index = 0; index < applyingChanges_.Size(); ++index) {
            const DeferredChange change = applyingChanges_[index];
            if (change.kind == DeferredChangeKind::Enable) {
                ApplyDeferredChange(change);
            }
        }

        for (usize index = 0; index < applyingChanges_.Size(); ++index) {
            const DeferredChange change = applyingChanges_[index];
            if (change.kind == DeferredChangeKind::Destroy) {
                ApplyDeferredChange(change);
            }
        }

        applyingChanges_.Clear();
    }

    changeApplying_ = false;
    if (!deferredChanges_.IsEmpty()) {
        ++deferredChangeApplies_;
        if (changeCarryApplies_++ == 0) {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Deferred enable and destroy requests used their {Rounds} rounds; {Count} "
                         "requests carry over to the next script stage end ({Code})",
                         MaxChangeApplyRounds, deferredChanges_.Size(), DiagDeferredChangesCarried);
        }

        return;
    }

    if (changeCarryApplies_ != 0) {
        LogContextScope context("World", Name());
        Log::Info(LogWorld,
                  "Deferred enable and destroy requests caught up after carrying over {Applies} "
                  "times ({Code})",
                  changeCarryApplies_, DiagDeferredChangesCarried);
        changeCarryApplies_ = 0;
    }
}

void World::DropDeferredChanges() noexcept {
    // 종료 정리는 hook 밖에서만 시작한다(EndPlay·Shutdown·Initialize는 HookScope 안에서 Busy다).
    if (changeApplying_) {
        platform::Fatal("World cleanup dropped deferred changes while applying them");
    }

    const usize dropped = deferredChanges_.Size();
    changeCarryApplies_ = 0;
    if (dropped == 0) {
        return;
    }

    TakeDeferredChanges();
    applyingChanges_.Clear();
    LogContextScope context("World", Name());
    Log::Info(LogWorld,
              "World cleanup dropped {Count} deferred enable and destroy requests; their targets "
              "were cleaned up with the World ({Code})",
              dropped, DiagDeferredChangesDropped);
}

} // namespace rocks
