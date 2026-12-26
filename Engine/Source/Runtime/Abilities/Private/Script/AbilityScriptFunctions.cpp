#include "AbilityScriptFunctions.h"

#include <Abilities/Ability.generated.h>

namespace rocks::detail {

Result<AbilityScriptFunctions> AbilityScriptFunctions::Find(TypeRegistry& types) noexcept {
    // AbilityScriptFunction의 순서다.
    constexpr StringView Names[] = {
        "ReceiveCanActivate",
        "ReceiveCanActivateFromEvent",
        "ReceiveActivate",
        "ReceiveActivateFromEvent",
        "ReceiveEnd",
        "ReceiveGranted",
        "ReceiveRemoved",
        "ReceiveAvatarSet",
        "ReceiveInputPressed",
        "ReceiveInputReleased",
        "ReceivePrepareCost",
        "ReceivePrepareCooldown",
        "ReceiveCanPayExtraCost",
        "ReceivePayExtraCost",
    };
    AbilityScriptFunctions functions;
    const auto found = functions.FindAll(types, TypeIdOf<Ability>(), Names);
    return found ? Result<AbilityScriptFunctions>::Success(functions)
                 : Result<AbilityScriptFunctions>::Failure(found.Error());
}

} // namespace rocks::detail
