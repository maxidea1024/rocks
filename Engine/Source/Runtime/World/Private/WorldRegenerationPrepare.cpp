#include "WorldInternal.h"

#include <Core/ScopeExit.h>
#include <World/World.h>

// 스크립트 재생성 앞에 World 장부 밖 객체를 놓게 하는 알림이다(Docs/Design/WorldStreaming 4.6절).
namespace rocks {

Result<void> World::AddRegenerationPrepareListener(RegenerationPrepareListener listener,
                                                   void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (preparingRegeneration_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const RegenerationPrepareEntry& entry : regenerationPrepareListeners_) {
        if (entry.listener == listener && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return regenerationPrepareListeners_.TryPushBack(RegenerationPrepareEntry{listener, owner});
}

Result<void> World::RemoveRegenerationPrepareListener(RegenerationPrepareListener listener,
                                                      void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (preparingRegeneration_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize at = 0; at < regenerationPrepareListeners_.Size(); ++at) {
        const RegenerationPrepareEntry& entry = regenerationPrepareListeners_[at];
        if (entry.listener == listener && entry.owner == owner) {
            return regenerationPrepareListeners_.TryRemoveAt(at);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> World::NotifyRegenerationPrepare() noexcept {
    if (preparingRegeneration_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    bool released = false;
    {
        preparingRegeneration_ = true;
        auto restore = MakeScopeExit([this]() noexcept { preparingRegeneration_ = false; });
        for (const RegenerationPrepareEntry& entry : regenerationPrepareListeners_) {
            released = entry.listener(entry.owner, *this) || released;
        }
    }

    if (!released) {
        return Result<void>::Success();
    }

    // 놓은 객체는 회수될 때까지 재생성 대상에 보인다. 프레임에 나누지 않고 지금 회수한다.
    if (!RunFullCollection()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    while (objects_.HasPendingReclaim()) {
        const uint64 before = objects_.LastGcReport().reclaimed;
        auto drained = objects_.DrainRetired(Access(), detail::UnboundedFinishBudget);
        // 다른 쪽이 붙잡은 객체는 놓일 때 회수된다.
        if (!drained || objects_.LastGcReport().reclaimed == before) {
            break;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
