#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과를 적용한 결과다(Docs/Design/Abilities 4.1절).
ROCKS_ENUM(ScriptType)
enum class AbilityEffectOutcome : uint8 {
    // 대상의 사정으로 적용하지 않았다. 이유는 AbilityEffectRefusal이다.
    Refused,
    // 즉시 효과를 한 번 실행했다.
    Executed,
    // 시간 효과가 붙었거나 이미 붙은 것에 쌓였다.
    Attached,
};

} // namespace rocks
