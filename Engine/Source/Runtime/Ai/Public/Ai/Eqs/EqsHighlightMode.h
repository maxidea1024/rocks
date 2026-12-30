#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 디버그 화면에 크게 그릴 EQS item의 범위다(UE EEnvQueryHightlightMode — Docs/Design/AiRuntime
// 16.3절).
ROCKS_ENUM()
enum class EqsHighlightMode : uint8 {
    // 모두 크게 그린다.
    All,
    // 가장 높은 점수의 95% 이상이다.
    Best5Pct,
    // 가장 높은 점수의 75% 이상이다.
    Best25Pct
};

} // namespace rocks
