#include <Ai/AiSystemSwitch.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.generated.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <World/Component.generated.h>
#include <World/World.h>

#include "../AiLog.h"

// perception 자극 원천 component다(Docs/Design/AiRuntime 9.12절 — UE
// AIPerceptionStimuliSourceComponent.cpp).
namespace rocks {

AiPerceptionStimuliSourceComponent::AiPerceptionStimuliSourceComponent(
    Allocator& allocator) noexcept
    : Component(allocator), registerAsSourceForSenses(allocator) {
}

Result<void> AiPerceptionStimuliSourceComponent::OnAwake() noexcept {
    // UE OnRegister: 빈 칸을 지우고 자동 등록이면 등록한다.
    for (usize index = registerAsSourceForSenses.Size(); index > 0; --index) {
        if (registerAsSourceForSenses[index - 1].IsNone()) {
            (void)registerAsSourceForSenses.TryRemoveAt(index - 1);
        }
    }

    if (autoRegisterAsSource && IsAiSystemEnabled(GetWorld())) {
        if (auto registered = RegisterWithPerceptionSystem(); !registered) {
            Log::Warning(LogAiPerception,
                         "Perception source #{Slot} could not register its owner ({Error})",
                         Handle().slot, ErrorCodeName(registered.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> AiPerceptionStimuliSourceComponent::RegisterWithPerceptionSystem() noexcept {
    // UE RegisterWithPerceptionSystem.
    if (successfullyRegistered_) {
        return Result<void>::Success();
    }

    if (registerAsSourceForSenses.IsEmpty()) {
        successfullyRegistered_ = true;
        return Result<void>::Success();
    }

    AiPerceptionSystem* system = FindActiveAiSubsystem<AiPerceptionSystem>(GetWorld());
    if (system == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const ObjectHandle owner = GetOwner();
    for (const Name sense : registerAsSourceForSenses) {
        auto registered = system->RegisterSource(sense, owner);
        if (registered) {
            successfullyRegistered_ = true;
        } else if (registered.Error() == ErrorCode::NotFound) {
            Log::Warning(LogAiPerception, "Perception source #{Slot}: unknown sense",
                         Handle().slot);
        } else {
            return registered;
        }
    }

    return Result<void>::Success();
}

Result<void> AiPerceptionStimuliSourceComponent::RegisterForSense(Name sense) noexcept {
    // UE RegisterForSense.
    if (sense.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AiPerceptionSystem* system = FindActiveAiSubsystem<AiPerceptionSystem>(GetWorld());
    if (system == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!successfullyRegistered_ && !registerAsSourceForSenses.IsEmpty()) {
        Log::Warning(LogAiPerception,
                     "Perception source #{Slot} registers for one sense before registering with "
                     "the perception system: it is a source for only this sense",
                     Handle().slot);
    }

    if (auto registered = system->RegisterSource(sense, GetOwner()); !registered) {
        return registered;
    }

    bool listed = false;
    for (const Name existing : registerAsSourceForSenses) {
        listed = listed || existing == sense;
    }

    if (!listed) {
        if (auto pushed = registerAsSourceForSenses.TryPushBack(sense); !pushed) {
            return pushed;
        }
    }

    successfullyRegistered_ = true;
    return Result<void>::Success();
}

void AiPerceptionStimuliSourceComponent::UnregisterFromPerceptionSystem() noexcept {
    // UE UnregisterFromPerceptionSystem.
    if (!successfullyRegistered_) {
        return;
    }

    if (AiPerceptionSystem* system = GetWorld().GetSubsystem<AiPerceptionSystem>()) {
        const ObjectHandle owner = GetOwner();
        for (const Name sense : registerAsSourceForSenses) {
            const AiSenseId id = system->SenseIdOf(sense);
            if (id != InvalidAiSenseId) {
                system->UnregisterSource(owner, id);
            }
        }
    }

    successfullyRegistered_ = false;
}

void AiPerceptionStimuliSourceComponent::UnregisterFromSense(Name sense) noexcept {
    // UE UnregisterFromSense.
    if (sense.IsNone()) {
        return;
    }

    AiPerceptionSystem* system = GetWorld().GetSubsystem<AiPerceptionSystem>();
    if (system == nullptr) {
        return;
    }

    const AiSenseId id = system->SenseIdOf(sense);
    if (id != InvalidAiSenseId) {
        system->UnregisterSource(GetOwner(), id);
    }

    for (usize index = 0; index < registerAsSourceForSenses.Size(); ++index) {
        if (registerAsSourceForSenses[index] == sense) {
            (void)registerAsSourceForSenses.TryRemoveAtSwap(index);
            break;
        }
    }

    successfullyRegistered_ = !registerAsSourceForSenses.IsEmpty();
}

} // namespace rocks
