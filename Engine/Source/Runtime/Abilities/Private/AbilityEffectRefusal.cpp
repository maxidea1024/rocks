#include <Abilities/AbilityEffectRefusal.h>

namespace rocks {

const char* AbilityEffectRefusalName(AbilityEffectRefusal refusal) noexcept {
    switch (refusal) {
    case AbilityEffectRefusal::None:
        return "None";
    case AbilityEffectRefusal::StackOverflow:
        return "StackOverflow";
    case AbilityEffectRefusal::InvalidMagnitude:
        return "InvalidMagnitude";
    case AbilityEffectRefusal::InvalidDuration:
        return "InvalidDuration";
    case AbilityEffectRefusal::TooDeep:
        return "TooDeep";
    }

    return "Unknown";
}

} // namespace rocks
