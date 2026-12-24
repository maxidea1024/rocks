#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// World의 일정에 있는 일이다. 같은 시각이면 작은 값이 먼저다. 그래서 5초짜리 1초 주기 효과의 다섯
// 번째 실행이 끝남보다 먼저이고, 5초를 기다린 능력은 그 효과가 끝난 것을 본다(Docs/Design/Abilities
// 4.4절, 7.1절).
enum class EffectScheduleKind : uint8 {
    Period,
    Expiry,
    // 능력의 task가 정한 때다.
    Timer,
};

} // namespace rocks::detail
