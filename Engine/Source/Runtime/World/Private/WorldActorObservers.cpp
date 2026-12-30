#include <World/World.h>

namespace rocks {

// --- Actor 관찰자(Docs/Design/EngineRuntime 44.13절) ---

Result<void> World::AddActorObserver(ActorObserver observer, void* context) noexcept {
    if (observer == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ActorObserverEntry& entry : actorObservers_) {
        if (entry.observer == observer && entry.context == context) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return actorObservers_.TryPushBack(ActorObserverEntry{observer, context});
}

Result<void> World::RemoveActorObserver(ActorObserver observer, void* context) noexcept {
    for (usize index = 0; index < actorObservers_.Size(); ++index) {
        ActorObserverEntry& entry = actorObservers_[index];
        if (observer == nullptr || entry.observer != observer || entry.context != context) {
            continue;
        }

        if (actorNoticeDepth_ == 0) {
            return actorObservers_.TryRemoveAt(index);
        }

        // 알리는 중에는 자리를 당기지 않는다. 돌고 있는 순회가 다음 관찰자를 건너뛴다.
        entry = ActorObserverEntry{};
        actorObserversRemoved_ = true;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool World::IsActorStartAnnounced(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->startAnnounced;
}

bool World::IsActorAnnounced(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && (record->startAnnounced || record->placementAnnounced);
}

void World::AnnounceActorStart(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || record->startAnnounced) {
        return;
    }

    record->startAnnounced = true;
    NotifyActorObservers(ActorNotice{ActorNoticeKind::Starting, actor, ObjectHandle{}});
}

void World::NoticeAnnouncedActor(ActorNoticeKind kind, ObjectHandle actor,
                                 ObjectHandle component) noexcept {
    if (IsActorAnnounced(actor)) {
        NotifyActorObservers(ActorNotice{kind, actor, component});
    }
}

void World::NotifyActorObservers(const ActorNotice& notice) noexcept {
    // 이 알림이 시작할 때 있던 관찰자까지만 부른다.
    const usize count = actorObservers_.Size();
    if (count == 0) {
        return;
    }

    ++actorNoticeDepth_;
    {
        HookScope hooks(*this);
        for (usize index = 0; index < count; ++index) {
            // 관찰자가 더해지면 배열이 옮겨질 수 있으므로 복사해 부른다.
            const ActorObserverEntry entry = actorObservers_[index];
            if (entry.observer != nullptr) {
                entry.observer(entry.context, *this, notice);
            }
        }
    }

    if (--actorNoticeDepth_ != 0 || !actorObserversRemoved_) {
        return;
    }

    actorObserversRemoved_ = false;
    for (usize index = actorObservers_.Size(); index > 0; --index) {
        if (actorObservers_[index - 1].observer == nullptr) {
            (void)actorObservers_.TryRemoveAt(index - 1);
        }
    }
}

} // namespace rocks
