#pragma once

namespace rocks {

// 능력의 남은 재사용 대기다(Docs/Design/Abilities 6.5절). 시간은 초다.
struct AbilityCooldownTime {
    // 가장 늦게 끝나는 대기 효과의 남은 시간과 전체 시간이다. endless면 0이다.
    float remaining = 0.0f;
    float duration = 0.0f;
    // 언제 끝나는지 정해지지 않았다. 끝이 없는 효과, 코드로 건 태그, 도는 능력의 태그 가운데 하나가
    // 막고 있다.
    bool endless = false;
};

} // namespace rocks
