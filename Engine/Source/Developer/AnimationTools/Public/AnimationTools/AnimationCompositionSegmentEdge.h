#pragma once

#include <Base/Types.h>

namespace rocks {

// 타임라인에서 세그먼트의 어느 끝을 끄는지다. 거꾸로 재생하는 세그먼트는 Front가 클립의 끝이다.
enum class AnimationCompositionSegmentEdge : uint8 {
    Front,
    Back
};

} // namespace rocks
