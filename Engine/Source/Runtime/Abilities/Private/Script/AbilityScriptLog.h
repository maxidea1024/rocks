#pragma once

#include <Abilities/AbilitiesLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>

namespace rocks::detail {

// 스크립트가 부른 type의 function이 하지 못한 까닭을 남긴다.
inline void WarnAbilityScript(StringView type, StringView function, ErrorCode error) noexcept {
    Log::Warning(LogAbilities, "Sparks '{Type}.{Function}' failed: {Error}", type, function,
                 ErrorCodeName(error));
}

} // namespace rocks::detail
