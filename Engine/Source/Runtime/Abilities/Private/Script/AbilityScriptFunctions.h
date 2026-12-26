#pragma once

#include "ScriptFunctionIds.h"

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::detail {

// Ability의 Receive 함수다(Docs/Design/Abilities 9.1절).
enum class AbilityScriptFunction : uint8 {
    CanActivate,
    CanActivateFromEvent,
    Activate,
    ActivateFromEvent,
    End,
    Granted,
    Removed,
    AvatarSet,
    InputPressed,
    InputReleased,
    PrepareCost,
    PrepareCooldown,
    CanPayExtraCost,
    PayExtraCost,
    Count,
};

// Receive 함수의 ID다. World마다 한 번 찾는다.
class AbilityScriptFunctions : public ScriptFunctionIds<AbilityScriptFunction> {
public:
    // 오류: Ability의 함수가 등록되지 않았으면 NotFound.
    static Result<AbilityScriptFunctions> Find(TypeRegistry& types) noexcept;
};

} // namespace rocks::detail
