#include "AbilityScriptFunctions.h"

#include <Abilities/Ability.generated.h>
#include <Core/Text/StringView.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>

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
    static_assert(sizeof(Names) / sizeof(Names[0]) == FunctionCount);
    AbilityScriptFunctions functions;
    for (usize index = 0; index < FunctionCount; ++index) {
        const auto found = types.FindFunctionByName(TypeIdOf<Ability>(), Names[index]);
        if (!found) {
            return Result<AbilityScriptFunctions>::Failure(found.Error());
        }

        functions.ids_[index] = found.Value().Schema().id;
    }

    return Result<AbilityScriptFunctions>::Success(functions);
}

} // namespace rocks::detail
