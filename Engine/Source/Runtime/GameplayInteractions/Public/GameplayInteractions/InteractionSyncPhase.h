#pragma once

#include <Base/Types.h>

namespace rocks {

// SyncSlotTagTransitionTask가 기다리는 것이다(UE EGameplayInteractionSyncSlotTransitionState).
enum class InteractionSyncPhase : uint8 {
    WaitingForFrom,
    WaitingForTo,
    Completed
};

} // namespace rocks
