#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컴포넌트가 시스템 나이를 늘리는 방식이다(UE ENiagaraAgeUpdateMode — Docs/Design/Plume/
// 08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md 8.20.1·8.20.4절).
ROCKS_ENUM()
enum class PlumeAgeUpdateMode : uint8 {
    // 프레임 dt(시간 배율을 곱한 값)로 한 번 tick한다.
    TickDeltaTime = 0,
    // 원하는 나이까지 seek한다(뒤로 가면 처음부터 다시 — 한 프레임 최대 시간까지 여러 step).
    DesiredAge = 1,
    // 원하는 나이 차를 작은 step 하나로만 따라간다(멀면 다시 시작 — seek 없음).
    DesiredAgeNoSeek = 2,
};

} // namespace rocks
