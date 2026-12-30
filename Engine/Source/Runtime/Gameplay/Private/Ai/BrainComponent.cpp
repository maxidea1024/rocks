#include <Core/Diagnostics/Log.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/GameplayTypes.h>
#include <World/Component.generated.h>

namespace rocks {

BrainComponent::~BrainComponent() noexcept = default;

void BrainComponent::HandleMessage(const AiMessage& message) noexcept {
    // UE HandleMessage: 처리 대기열에 넣는다.
    auto pushed = messagesToProcess_.TryPushBack(message);
    if (!pushed) {
        Log::Error(LogGameplay, "Brain can't queue an AI message: {Error}",
                   ErrorCodeName(pushed.Error()));
    }
}

Result<AiMessageObserverHandle>
BrainComponent::RegisterMessageObserver(Name message, AiRequestId requestFilter,
                                        AiMessageObserver observer) noexcept {
    using Output = Result<AiMessageObserverHandle>;
    if (!observer.IsBound()) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<MessageObserverEntry>::TryMake(*allocator_, Move(observer));
    if (!made) {
        return Output::Failure(made.Error());
    }

    MessageObserverEntry& entry = *made.Value();
    entry.message = message;
    entry.requestFilter = requestFilter;
    entry.handle = nextMessageObserverHandle_++;
    auto pushed = messageObservers_.TryPushBack(Move(made.Value()));
    if (!pushed) {
        return Output::Failure(pushed.Error());
    }

    return Output::Success(entry.handle);
}

void BrainComponent::UnregisterMessageObserver(AiMessageObserverHandle handle) noexcept {
    if (handle == InvalidAiMessageObserverHandle) {
        return;
    }

    for (usize index = 0; index < messageObservers_.Size(); ++index) {
        MessageObserverEntry& entry = *messageObservers_[index];
        if (entry.removed || entry.handle != handle) {
            continue;
        }

        if (dispatchDepth_ == 0) {
            (void)messageObservers_.TryRemoveAt(index);
        } else {
            entry.removed = true;
        }

        return;
    }
}

bool BrainComponent::ProcessMessages() noexcept {
    // UE UBrainComponent::TickComponent: 지금 쌓인 수만큼 처리하고 앞에서 지운다. 관찰자가 새
    // 메시지를 넣으면 다음 처리다.
    const usize count = messagesToProcess_.Size();
    if (count == 0) {
        return false;
    }

    ++dispatchDepth_;
    for (usize index = 0; index < count; ++index) {
        // 관찰자가 대기열을 늘릴 수 있으므로 사본으로 보낸다(UE MessageCopy).
        const AiMessage message = messagesToProcess_[index];
        // 처리 중 등록한 관찰자도 이번 메시지를 받는다(UE는 매번 Num()을 다시 읽는다).
        for (usize observerIndex = 0; observerIndex < messageObservers_.Size(); ++observerIndex) {
            MessageObserverEntry& entry = *messageObservers_[observerIndex];
            if (entry.removed || entry.message != message.messageName) {
                continue;
            }

            if (entry.requestFilter.IsValid() &&
                !(message.requestId.IsValid() &&
                  entry.requestFilter.IsEquivalent(message.requestId))) {
                continue;
            }

            entry.observer.Execute(*this, message);
        }
    }

    --dispatchDepth_;
    (void)messagesToProcess_.TryRemoveAt(0, count);
    if (dispatchDepth_ == 0) {
        SweepRemovedMessageObservers();
    }

    return true;
}

AiLogicResuming BrainComponent::ResumeLogic(StringView reason) noexcept {
    Log::Info(LogGameplay, "Execution updates: RESUMED ({Reason})", reason);

    // UE: 잠금 해제 때 다시 시작 요청이 있으면 이어 가지 않고 다시 시작한다.
    if (restartLogicOnUnlock_) {
        restartLogicOnUnlock_ = false;
        RestartLogic();
        return AiLogicResuming::RestartedInstead;
    }

    return AiLogicResuming::Continue;
}

void BrainComponent::LockResource(AiRequestPriority priority) noexcept {
    const bool wasLocked = resourceLock_.IsLocked();
    resourceLock_.SetLock(priority);
    if (wasLocked) {
        return;
    }

    String reason(*allocator_);
    auto described = reason.TryAppend(StringView("Locking Resource with source "));
    if (described) {
        described = resourceLock_.DescribeLockPriorities(reason);
    }

    if (!described) {
        Log::Error(LogGameplay, "Brain can't describe its resource lock: {Error}",
                   ErrorCodeName(described.Error()));
        PauseLogic(StringView("Locking Resource"));
        return;
    }

    PauseLogic(reason.View());
}

void BrainComponent::ClearResourceLock(AiRequestPriority priority) noexcept {
    resourceLock_.ClearLock(priority);
    if (!resourceLock_.IsLocked()) {
        (void)ResumeLogic(StringView("unlocked"));
    }
}

void BrainComponent::ForceUnlockResource() noexcept {
    resourceLock_.ForceClearAllLocks();
    (void)ResumeLogic(StringView("unlocked: forced"));
}

void BrainComponent::RequestLogicRestartOnUnlock() noexcept {
    if (resourceLock_.IsLocked()) {
        Log::Info(LogGameplay, "Scheduling Logic Restart on next brain unlocking");
        restartLogicOnUnlock_ = true;
    }
}

void BrainComponent::SweepRemovedMessageObservers() noexcept {
    for (usize index = 0; index < messageObservers_.Size();) {
        if (messageObservers_[index]->removed) {
            (void)messageObservers_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

} // namespace rocks
