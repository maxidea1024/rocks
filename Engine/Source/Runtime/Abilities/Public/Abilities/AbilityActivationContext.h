#pragma once

#include <Abilities/AbilityHandle.h>

namespace rocks {

struct AbilityEventData;

// 능력을 시작시킨 문맥이다(Docs/Design/Abilities 6.2절).
struct AbilityActivationContext {
    AbilityHandle ability{};
    // 이벤트나 태그가 시작시켰으면 그 값이다(6.6절). 아니면 null이다. 부르는 동안만 유효하다. 뒤에
    // 쓰려면 AbilityEventData::TryClone으로 베낀다.
    const AbilityEventData* event = nullptr;
};

} // namespace rocks
