#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 세그먼트의 막대가 보이는 상태다(Docs/Design/AnimationComposition 13.8.3절).
enum class AnimationCompositionSegmentState : uint8 {
    Ready,
    // 클립보다 긴 구간을 쓴다. 클립을 짧게 다시 임포트하면 생긴다. 그 밖의 문제는 없다.
    TooLong,
    Broken,
};

} // namespace rocks::editor
