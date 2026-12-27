#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

// --- 복제 설정과 함께 복제할 객체(Docs/Design/GameNetworking 6.23절) ---

Result<World::ActorRecord*> World::FindReplicationRecord(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<ActorRecord*>::Failure(ErrorCode::StaleHandle);
    }

    if (record->state == ActorState::PendingDestroy) {
        return Result<ActorRecord*>::Failure(ErrorCode::Destroyed);
    }

    if (record->netReceived) {
        if (!record->netChangeWarned) {
            record->netChangeWarned = true;
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Replication of actor #{Slot} can only be changed on the server; check "
                         "HasAuthority first ({Code})",
                         actor.slot, DiagReplicationChangeOnClient);
        }

        return Result<ActorRecord*>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<ActorRecord*>::Success(record);
}

Result<void> World::CheckActorReplicationChange(ObjectHandle actor) noexcept {
    auto found = FindReplicationRecord(actor);
    return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
}

Result<void> World::SetActorReplicated(ObjectHandle actor, bool replicated) noexcept {
    auto found = FindReplicationRecord(actor);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (replicated && found.Value()->goneOnClients) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Replication of placed actor #{Slot} cannot be turned on again: clients "
                     "already destroyed their copy (Actor::StopReplication)",
                     actor.slot);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 표시를 먼저 지운다. setter의 알림을 받은 관찰자가 새 상태를 읽는다.
    const bool stopped = found.Value()->netStopped;
    const bool refused = found.Value()->netRefused;
    const bool revived = replicated && (stopped || refused);
    if (revived) {
        found.Value()->netStopped = false;
        found.Value()->netRefused = false;
    }

    bool changed = false;
    bool written = false;
    auto assigned = With<Actor>(actor, [&](Actor& value) noexcept {
        ActorReplication next = value.replication_;
        changed = next.enabled != replicated;
        next.enabled = replicated;
        auto set = value.AssignReplication(next);
        written = value.replication_.enabled == replicated;
        return set;
    });
    // 값을 썼지만 구독자가 통지 안에서 다시 끈 것은 실패가 아니다.
    if (!assigned && !written) {
        if (ActorRecord* record = FindActorRecord(actor); record != nullptr && revived) {
            record->netStopped = stopped;
            record->netRefused = refused;
        }

        return assigned;
    }

    // 값이 그대로면 setter는 알리지 않는다.
    if (!changed && revived) {
        NoticeAnnouncedActor(ActorNoticeKind::ReplicationChanged, actor, ObjectHandle{});
    }

    return assigned;
}

void World::OnActorReplicationAssigned(ObjectHandle actor, bool enabled) noexcept {
    // 한 번이라도 켰으면 그 뒤로는 스스로 복제하거나 떼어 낸 것이다.
    if (ActorRecord* record = FindActorRecord(actor);
        enabled && record != nullptr && record->prefab) {
        record->prefab->origin.companion = false;
    }

    // 레벨의 Actor는 클라이언트에도 있다. 시작하기 앞에 없어져도 끝을 알리도록 켜는 순간부터
    // 알린다. 명단의 Actor는 Placed가 표시를 세운다.
    if (ActorRecord* record = FindActorRecord(actor); enabled && record != nullptr &&
                                                      record->fromLevel && !record->netPlaced &&
                                                      record->state != ActorState::PendingDestroy) {
        const LevelRecord* level = FindLevelRecord(record->level);
        record->placementAnnounced =
            record->placementAnnounced || (level != nullptr && level->roster);
    }

    NoticeAnnouncedActor(ActorNoticeKind::ReplicationChanged, actor, ObjectHandle{});
}

Result<void> World::StopActorReplication(ObjectHandle actor, bool keepOnClients) noexcept {
    auto found = FindReplicationRecord(actor);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!WantsActorReplication(actor)) {
        return Result<void>::Success();
    }

    // 레벨과 수명이 같은 것은 클라이언트에서도 지울 수 없다.
    if (!keepOnClients && (IsProtectedWorldSettings(actor) || IsProtectedLevelScript(actor))) {
        Log::Error(LogWorld,
                   "Actor #{Slot} lives as long as its level, so clients cannot remove it. End its "
                   "replication with StopReplication(true)",
                   actor.slot);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ActorRecord& record = *found.Value();
    record.netStopped = true;
    // 레벨에서 온 것은 클라이언트도 레벨을 올려 만든다. 없앤 것을 되살릴 길이 없다.
    record.goneOnClients =
        !keepOnClients && record.fromLevel && GetLevelNetKey(record.level) != Guid{};
    placedRevision_ += record.goneOnClients ? 1 : 0;
    if (IsActorAnnounced(actor)) {
        ActorNotice notice;
        notice.kind = ActorNoticeKind::ReplicationStopped;
        notice.actor = actor;
        notice.keepOnClients = keepOnClients;
        NotifyActorObservers(notice);
    }

    return Result<void>::Success();
}

bool World::WantsActorReplication(ObjectHandle actor) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || record->netStopped || record->netRefused) {
        return false;
    }

    auto enabled =
        With<Actor>(actor, [](Actor& value) noexcept { return value.replication_.enabled; });
    return enabled && enabled.Value();
}

Result<void> World::MarkActorReplicationRefused(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->netRefused = true;
    return Result<void>::Success();
}

bool World::IsWithinActor(ObjectHandle object, ObjectHandle actor) const noexcept {
    // Outer 사슬은 유한하다(패키지에서 끝난다).
    ObjectHandle current = object;
    while (!current.IsNull()) {
        auto outer = objects_.GetOuter(Access(), current);
        if (!outer) {
            return false;
        }

        current = outer.Value();
        if (current == actor) {
            return true;
        }
    }

    return false;
}

Result<void> World::AddReplicatedSubobject(ObjectHandle actor, ObjectHandle object) noexcept {
    auto found = FindReplicationRecord(actor);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 재생성이 목록의 handle을 옮기는 중이다.
    if (remappingHandles_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const ComponentRecord* component = componentRecords_.Find(object.slot);
    if (object.IsNull() || (component != nullptr && component->component == object)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto type = objects_.AcquireType(Access(), object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const bool isReplicated = type.Value().NetFieldCount() != 0 || type.Value().NetRpcCount() != 0;
    if (!isReplicated || !IsWithinActor(object, actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 게임이 빼지 않고 버린 객체가 쌓이지 않게 한다. 알림을 거치므로 레코드를 다시 찾는다.
    DropLostSubobjects(actor);
    found = FindReplicationRecord(actor);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    ActorRecord& record = *found.Value();
    if (!record.netSubobjects) {
        auto made = UniquePtr<Array<ObjectHandle>>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        record.netSubobjects = Move(made.Value());
    }

    Array<ObjectHandle>& list = *record.netSubobjects;
    if (list.Contains(object)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto pushed = list.TryPushBack(object); !pushed) {
        return pushed;
    }

    NoticeAnnouncedActor(ActorNoticeKind::SubobjectAdded, actor, object);
    return Result<void>::Success();
}

void World::DropLostSubobjects(ObjectHandle actor) noexcept {
    usize index = ReplicatedSubobjects(actor).Size();
    while (index > 0) {
        --index;
        ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr || !record->netSubobjects || index >= record->netSubobjects->Size()) {
            continue;
        }

        const ObjectHandle object = (*record->netSubobjects)[index];
        if (!objects_.GetOuter(Access(), object)) {
            (void)record->netSubobjects->TryRemoveAt(index);
            NoticeAnnouncedActor(ActorNoticeKind::SubobjectRemoved, actor, object);
        }
    }
}

Result<void> World::RemoveReplicatedSubobject(ObjectHandle actor, ObjectHandle object) noexcept {
    auto found = FindReplicationRecord(actor);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (remappingHandles_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ActorRecord& record = *found.Value();
    const usize at =
        record.netSubobjects ? record.netSubobjects->Find(object) : Array<ObjectHandle>::NotFound;
    if (at == Array<ObjectHandle>::NotFound) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    (void)record.netSubobjects->TryRemoveAt(at);
    NoticeAnnouncedActor(ActorNoticeKind::SubobjectRemoved, actor, object);
    return Result<void>::Success();
}

Span<const ObjectHandle> World::ReplicatedSubobjects(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->netSubobjects ? record->netSubobjects->View()
                                                      : Span<const ObjectHandle>();
}

uint32 World::RemapReplicatedSubobjects(ActorRecord& record, ActorRegenerationRemap remap,
                                        void* user) noexcept {
    if (!record.netSubobjects) {
        return 0;
    }

    uint32 changed = 0;
    Array<ObjectHandle>& list = *record.netSubobjects;
    for (usize index = list.Size(); index > 0; --index) {
        const ObjectHandle old = list[index - 1];
        ObjectHandle moved = old;
        (void)RemapRegenerationHandle(moved, remap, user);
        // 옛 Actor와 함께 끝났고 대신할 것이 없는 객체는 뺀다.
        if (moved == old && !IsEndedForRegeneration(old)) {
            continue;
        }

        const bool dropped = moved == old || moved.IsNull() || list.Contains(moved);
        if (dropped) {
            (void)list.TryRemoveAt(index - 1);
        } else {
            list[index - 1] = moved;
        }

        ++changed;
        NoticeAnnouncedActor(ActorNoticeKind::SubobjectRemoved, record.handle, old);
        if (!dropped) {
            NoticeAnnouncedActor(ActorNoticeKind::SubobjectAdded, record.handle, moved);
        }
    }

    return changed;
}

} // namespace rocks
