#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬의 본을 어디에 놓는지다(Docs/Design/PoseRetarget 3.3절 — UE EFKChainTranslationMode).
ROCKS_ENUM()
enum class RetargetTranslationMode : uint8 {
    // 뼈의 길이를 지킨다.
    None,
    // 원본의 자리에 골반 step의 비율을 곱한 곳이다.
    GloballyScaled,
    // 원본의 자리다.
    Absolute,
    // 원본 사슬 전체가 늘어난 비율로 뼈마다 늘인다.
    StretchUniformly,
    // 원본의 가장 가까운 뼈가 늘어난 비율로 늘인다.
    StretchNonUniformly,
    // 원본 뼈의 방향과 늘어난 비율을 따른다.
    OrientAndScale,
};

} // namespace rocks
