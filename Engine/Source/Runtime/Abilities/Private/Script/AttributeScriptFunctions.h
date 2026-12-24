#pragma once

#include "ScriptFunctionIds.h"

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::detail {

// AttributeSet의 Receive 함수다(Docs/Design/Abilities 9.6절).
enum class AttributeScriptFunction : uint8 {
    ClampBase,
    ClampCurrent,
    BaseChanged,
    CurrentChanged,
    CanExecute,
    ExecutionMagnitude,
    EffectExecuted,
    StackRule,
    Count,
};

// Receive 함수의 ID다. World마다 한 번 찾는다.
class AttributeScriptFunctions : public ScriptFunctionIds<AttributeScriptFunction> {
public:
    static StringView Name(AttributeScriptFunction function) noexcept;

    // 오류: AttributeSet의 함수가 등록되지 않았으면 NotFound.
    static Result<AttributeScriptFunctions> Find(TypeRegistry& types) noexcept;
};

} // namespace rocks::detail
