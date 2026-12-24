#include "AttributeScriptFunctions.h"

#include <Abilities/AttributeSet.generated.h>

namespace rocks::detail {

Result<AttributeScriptFunctions> AttributeScriptFunctions::Find(TypeRegistry& types) noexcept {
    // AttributeScriptFunction의 순서다.
    constexpr StringView Names[] = {
        "ReceiveClampBase",      "ReceiveClampCurrent", "ReceiveBaseChanged",
        "ReceiveCurrentChanged", "ReceiveCanExecute",   "ReceiveExecutionMagnitude",
        "ReceiveEffectExecuted", "ReceiveStackRule",
    };
    AttributeScriptFunctions functions;
    const auto found = functions.FindAll(types, TypeIdOf<AttributeSet>(), Names);
    return found ? Result<AttributeScriptFunctions>::Success(functions)
                 : Result<AttributeScriptFunctions>::Failure(found.Error());
}

} // namespace rocks::detail
