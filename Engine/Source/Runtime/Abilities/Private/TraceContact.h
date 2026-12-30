#pragma once

#include <World/Physics/HitResult.h>

namespace rocks {

// TargetTraceActor가 쏘는 길에서 만난 것 하나다(Docs/Design/Abilities 7.4절).
struct TraceContact {
    HitResult hit{};
    // 닿기까지 간 거리(cm)다. 구가 처음부터 닿아 있었으면 음수다.
    double reach = 0.0;
    // 걸러지면 그 뒤를 보지 않는다.
    bool stops = false;
};

} // namespace rocks
