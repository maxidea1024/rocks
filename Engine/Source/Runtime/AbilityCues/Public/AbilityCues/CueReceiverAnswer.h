#pragma once

#include <Base/Types.h>

namespace rocks {

// IAbilityCueReceiver의 답이다(Docs/Design/Abilities 8.6절).
enum class CueReceiverAnswer : uint8 {
    // 연출 에셋이 낸다.
    PassOn,
    // 스스로 냈다. 연출 에셋을 찾지 않는다.
    Handled,
};

} // namespace rocks
