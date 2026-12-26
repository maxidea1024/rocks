#include "AttributeScriptFunctions.h"

#include <Abilities/AttributeSet.generated.h>

namespace rocks::detail {

namespace {

// AttributeScriptFunction의 순서다.
constexpr StringView AttributeScriptFunctionNames[] = {
    "ReceiveClampBase",      "ReceiveClampCurrent", "ReceiveBaseChanged",
    "ReceiveCurrentChanged", "ReceiveCanExecute",   "ReceiveExecutionMagnitude",
    "ReceiveEffectExecuted", "ReceiveStackRule",
};

} // namespace

StringView AttributeScriptFunctions::Name(AttributeScriptFunction function) noexcept {
    return AttributeScriptFunctionNames[static_cast<usize>(function)];
}

Result<AttributeScriptFunctions> AttributeScriptFunctions::Find(TypeRegistry& types) noexcept {
    AttributeScriptFunctions functions;
    const auto found =
        functions.FindAll(types, TypeIdOf<AttributeSet>(), AttributeScriptFunctionNames);
    return found ? Result<AttributeScriptFunctions>::Success(functions)
                 : Result<AttributeScriptFunctions>::Failure(found.Error());
}

} // namespace rocks::detail
