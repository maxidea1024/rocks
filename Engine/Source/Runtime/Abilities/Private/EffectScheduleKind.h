#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 붙은 효과에 예정된 일이다. 같은 시각이면 작은 값이 먼저다. 그래서 5초짜리 1초 주기 효과의 다섯
// 번째 실행이 끝남보다 먼저다(Docs/Design/Abilities 4.4절).
enum class EffectScheduleKind : uint8 {
    Period,
    Expiry,
};

} // namespace rocks::detail
