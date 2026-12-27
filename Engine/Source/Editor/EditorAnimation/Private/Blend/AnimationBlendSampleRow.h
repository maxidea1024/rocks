#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 표본 하나의 행이다(Docs/Design/AnimationBlend 10.6.2절). 화면에 보이는 차례다.
enum class AnimationBlendSampleRow : uint8 {
    Horizontal,
    Vertical,
    Animation,
    RateScale,
    SingleFrame,
    IncludeInAnalyzeAll,
    // 분석하는 축이 있을 때만 있다.
    Move,
    Duplicate,
};

inline constexpr uint32 AnimationBlendSampleRowCount = 8;

} // namespace rocks::editor
