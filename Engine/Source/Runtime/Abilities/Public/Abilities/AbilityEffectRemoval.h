#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 붙어 있던 효과가 사라진 이유다(Docs/Design/Abilities 4.6절).
ROCKS_ENUM(ScriptType)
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
    // 컴포넌트가 World를 떠났다.
    ComponentLeft,
    // 저장한 상태로 바꾸느라 뗐다(10.3절).
    Restored,
};

} // namespace rocks
