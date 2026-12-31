#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Curves 탭의 거르기다(Docs/Design/AnimationGraph 27.6절). 값은 필터 줄의 차례다. 켠 것을 모두
// 만족하는 커브만 보인다.
enum class AnimationGraphCurveFilter : uint8 {
    // 캐릭터가 지금 내는 커브다. 덮은 커브는 내지 않아도 보인다.
    Active,
    MorphTarget,
    Material,
    Count
};

inline constexpr usize AnimationGraphCurveFilterCount =
    static_cast<usize>(AnimationGraphCurveFilter::Count);

} // namespace rocks::editor
