#pragma once

#include <Abilities/AbilityHandle.h>

namespace rocks {

// 능력을 시작시킨 문맥이다(Docs/Design/Abilities 6.2절).
struct AbilityActivationContext {
    AbilityHandle ability{};
};

} // namespace rocks
