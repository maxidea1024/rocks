#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 능력의 남은 재사용 대기다(Docs/Design/Abilities 6.5절). 시간은 초다.
ROCKS_STRUCT(ScriptType)
struct AbilityCooldownTime {
    ROCKS_GENERATED_BODY()

    // 가장 늦게 끝나는 대기 효과의 남은 시간과 전체 시간이다. endless면 0이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float remaining = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float duration = 0.0f;
    // 언제 끝나는지 정해지지 않았다. 끝이 없는 효과, 코드로 건 태그, 도는 능력의 태그 가운데 하나가
    // 막고 있다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool endless = false;
};

} // namespace rocks
