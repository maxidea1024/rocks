#include "AttachedExtensions.h"
#include "ModularGameplayLog.h"

#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModularGameplay/IInitStateParticipant.generated.h>
#include <ModularGameplay/IInitStateParticipant.h>
#include <ModularGameplay/InitStateParticipation.h>
#include <Object/Interface.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

InitStateParticipation::Participant
InitStateParticipation::Describe(Actor& owner, IInitStateParticipant& participant) noexcept {
    return Participant{owner.GetWorld(), participant, owner.Handle(), owner.Handle()};
}

InitStateParticipation::Participant
InitStateParticipation::Describe(Component& owner, IInitStateParticipant& participant) noexcept {
    return Participant{owner.GetWorld(), participant, owner.GetOwner(), owner.Handle()};
}

Result<void> InitStateParticipation::RegisterAs(const Participant& who) noexcept {
    ActorExtensionSubsystem* const extensions = detail::FindAttachedExtensions(who.world);
    return extensions != nullptr
               ? extensions->RegisterFeatureImplementer(who.world, who.actor,
                                                        who.participant.InitFeatureName(), who.self)
               : Result<void>::Success();
}

Result<void> InitStateParticipation::WatchAs(const Participant& who, Name feature,
                                             tags::TagId required, bool callIfReached) noexcept {
    ActorExtensionSubsystem* const extensions = detail::FindAttachedExtensions(who.world);
    if (extensions == nullptr) {
        return Result<void>::Success();
    }

    // 객체 주소가 아니라 handle을 쥔다. Unregister를 잊어도 사라진 객체를 부르지 않는다.
    auto handler = InitStateHandler::TryCreate(
        extensions->GetAllocator(), [self = who.self](const InitStateChange& change) noexcept {
            // 사라지기로 한 객체는 정리될 때까지 남아 있지만 더는 참여하지 않는다.
            auto borrow = change.world.Resolve<Object>(self);
            if (!borrow || change.world.IsDestroyRequested(self)) {
                return;
            }

            if (auto participant = ObjectCast<IInitStateParticipant>(borrow.Value());
                participant && participant.Value() != nullptr) {
                participant.Value()->OnActorInitStateChanged(change);
            }
        });
    if (!handler) {
        return Result<void>::Failure(handler.Error());
    }

    // 등록 직후의 알림을 앞의 감시도 듣지 않게 먼저 푼다.
    watch_.Reset();
    const uint32 changes = ++watchChanges_;
    auto watching = extensions->WatchActorInitState(who.world, who.actor, feature, required,
                                                    Move(handler.Value()), callIfReached);
    if (!watching) {
        return Result<void>::Failure(watching.Error());
    }

    // 등록 직후의 알림 안에서 스스로 빠졌거나 다시 감시했으면 그쪽이 나중이다.
    if (changes == watchChanges_) {
        watch_ = Move(watching.Value());
    }

    return Result<void>::Success();
}

Result<bool> InitStateParticipation::TryChangeStateAs(const Participant& who,
                                                      tags::TagId desired) noexcept {
    using Output = Result<bool>;
    ActorExtensionSubsystem* const extensions = detail::FindAttachedExtensions(who.world);
    if (extensions == nullptr) {
        return Output::Success(false);
    }

    const auto leaving = [&who]() noexcept {
        return who.world.IsDestroyRequested(who.self) || who.world.IsDestroyRequested(who.actor);
    };
    const Name feature = who.participant.InitFeatureName();
    const tags::TagId current = extensions->InitStateOf(who.actor, feature);
    if (current == desired || leaving()) {
        return Output::Success(false);
    }

    // 넘어가는 일(OnInitStateChanging)을 한 뒤에 거절되지 않게 먼저 본다. 거절되면 다음에 또 한다.
    if (auto checked =
            extensions->CheckInitStateStep(who.world, who.actor, feature, who.self, desired);
        !checked) {
        return Output::Failure(checked.Error());
    }

    if (!who.participant.CanChangeInitState(*extensions, current, desired)) {
        return Output::Success(false);
    }

    const uint32 departures = departures_;
    who.participant.OnInitStateChanging(*extensions, current, desired);
    // 넘어가는 일을 하다가 스스로 빠졌거나 파괴를 요청했으면 멈춘다.
    if (departures != departures_ || leaving()) {
        return Output::Success(false);
    }

    if (auto changed =
            extensions->ChangeFeatureInitState(who.world, who.actor, feature, who.self, desired);
        !changed) {
        return Output::Failure(changed.Error());
    }

    return Output::Success(true);
}

Result<tags::TagId>
InitStateParticipation::ContinueChainAs(const Participant& who,
                                        Span<const tags::TagId> states) noexcept {
    using Output = Result<tags::TagId>;
    ActorExtensionSubsystem* const extensions = detail::FindAttachedExtensions(who.world);
    if (extensions == nullptr) {
        return Output::Success({});
    }

    const Name feature = who.participant.InitFeatureName();
    for (usize index = 0; index + 1 < states.Size(); ++index) {
        // 알림 안에서 이미 더 나아갔을 수 있으므로 매번 다시 본다.
        if (extensions->InitStateOf(who.actor, feature) != states[index]) {
            continue;
        }

        auto moved = TryChangeStateAs(who, states[index + 1]);
        if (!moved) {
            return Output::Failure(moved.Error());
        }

        if (!moved.Value()) {
            break;
        }
    }

    return Output::Success(extensions->InitStateOf(who.actor, feature));
}

Result<void> InitStateParticipation::CheckOthersAs(const Participant& who) noexcept {
    ActorExtensionSubsystem* const extensions = detail::FindAttachedExtensions(who.world);
    return extensions != nullptr ? extensions->CheckInitStateParticipants(
                                       who.world, who.actor, who.participant.InitFeatureName())
                                 : Result<void>::Success();
}

void InitStateParticipation::UnregisterAs(const Participant& who) noexcept {
    ++departures_;
    ++watchChanges_;
    watch_.Reset();
    ActorExtensionSubsystem* const extensions = detail::FindAttachedExtensions(who.world);
    if (extensions == nullptr) {
        return;
    }

    // 확장을 받는 World이고 구현 객체가 있으므로 실패하지 않는다.
    if (who.self == who.actor) {
        (void)extensions->RemoveActorFeatures(who.world, who.actor);
    } else {
        (void)extensions->RemoveFeatureImplementer(who.world, who.actor, who.self);
    }
}

} // namespace rocks
