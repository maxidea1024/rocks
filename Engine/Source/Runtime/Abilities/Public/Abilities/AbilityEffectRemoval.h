#pragma once

#include <Base/Types.h>

namespace rocks {

// 붙어 있던 효과가 사라진 이유다(Docs/Design/Abilities 4.6절).
enum class AbilityEffectRemoval : uint8 {
    // 사라지지 않았다.
    None,
    // 기간이 끝났다.
    Expired,
    // 코드가 지웠다.
    Removed,
    // 쌓을 수 있는 수를 넘었고 clearOnOverflow가 켜져 있다.
    Overflow,
    // 대상의 태그가 효과를 지우는 조건에 맞았다(5.3절).
    TagConditions,
    // 에셋을 고쳐 다시 읽은 효과가 쌓였다. 효과는 남고, 앞 사본의 규칙만 이 이유로 끝난다. 효과의
    // 알림에는 나오지 않는다.
    Reloaded,
    // 컴포넌트가 World를 떠났다.
    ComponentLeft,
};

} // namespace rocks
