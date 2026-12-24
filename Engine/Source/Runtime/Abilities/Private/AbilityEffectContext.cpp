#include <Abilities/AbilityEffectContext.h>
#include <Core/Move.h>

namespace rocks {

Result<AbilityEffectContext> AbilityEffectContext::TryClone(Allocator& allocator) const noexcept {
    auto value = custom.TryClone(allocator);
    if (!value) {
        return Result<AbilityEffectContext>::Failure(value.Error());
    }

    AbilityEffectContext copy;
    copy.instigator = instigator;
    copy.causer = causer;
    copy.sourceComponent = sourceComponent;
    copy.sourceObject = sourceObject;
    copy.hit = hit;
    copy.origin = origin;
    copy.ability = ability;
    copy.abilityDefinition = abilityDefinition;
    copy.abilityLevel = abilityLevel;
    copy.custom = Move(value.Value());
    return Result<AbilityEffectContext>::Success(Move(copy));
}

} // namespace rocks
