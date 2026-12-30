#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과를 적용하지 않은 이유다(Docs/Design/Abilities 4.1절).
ROCKS_ENUM(ScriptType)
enum class AbilityEffectRefusal : uint8 {
    // 거절하지 않았다.
    None,
    // 쌓을 수 있는 수를 넘었다.
    StackOverflow,
    // 크기를 셈하지 못했다. 로그에 Error가 있다.
    InvalidMagnitude,
    // 기간이나 주기를 셈하지 못했거나 너무 짧다. 로그에 Error가 있다.
    InvalidDuration,
    // 효과가 효과를 너무 깊이 불렀다. 로그에 Error가 있다.
    TooDeep,
    // 효과의 규칙이 받지 않았다: 태그 조건, 확률, 직접 짠 조건, 게임 규칙(5.2절).
    Rule,
    // 대상에 붙어 있는 효과의 면역이 막았다.
    Immune,
};

// 로그에 쓰는 이름이다(정적 문자열). 예: "StackOverflow".
ROCKS_ABILITIES_API const char* AbilityEffectRefusalName(AbilityEffectRefusal refusal) noexcept;

} // namespace rocks
