#include "Blend/AnimationBlendSampleTime.h"

#include <AnimationRuntime/ClipTravel.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

ClipTravel MoveClipTime(double seconds, double moveSeconds, double length, bool loop) noexcept {
    using namespace animation_blend_detail;
    ROCKS_ASSERT(length >= 0.0 && seconds >= 0.0 && seconds <= length);
    ROCKS_ASSERT(!math::IsNaN(moveSeconds));
    if (!(length > 0.0)) {
        return {};
    }

    const WrappedValue to =
        WrapToLength(seconds + ClampDistance(moveSeconds, length), length, loop);
    return {seconds, to.value, CountedLoops(to.laps)};
}

} // namespace rocks
