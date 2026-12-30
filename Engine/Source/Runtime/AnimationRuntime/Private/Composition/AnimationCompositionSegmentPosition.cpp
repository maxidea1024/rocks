#include "AnimationCompositionSegmentLoops.h"

#include <AnimationRuntime/Composition/AnimationCompositionSegmentPosition.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

float FindAnimationCompositionSegmentPosition(const AnimationCompositionPlacedSegment& segment,
                                              uint32 loop, float clipTime) noexcept {
    ROCKS_ASSERT(loop < segment.loopCount);
    const animation_composition_detail::AnimationCompositionSegmentLoops loops(segment);
    const float time = math::Clamp(clipTime, segment.clipStartTime, segment.clipEndTime);
    const double position = loops.Position(loop, static_cast<double>(time));
    return static_cast<float>(math::Clamp(position, loops.Start(loop), loops.End(loop)));
}

} // namespace rocks
