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
    return {seconds, to.value, CountClipTravelLoops(to.laps)};
}

ClipTravel TravelClipTo(double seconds, double target, double length, bool loop) noexcept {
    ROCKS_ASSERT(seconds >= 0.0 && seconds <= length && target >= 0.0 && target <= length);
    const double distance = target - seconds;
    if (!loop || math::Abs(distance) <= length * 0.5) {
        return {seconds, target, 0};
    }

    // 처음과 끝은 같은 자리다.
    if (math::Abs(distance) == length) {
        return {target, target, 0};
    }

    return {seconds, target, distance > 0.0 ? -1 : 1};
}

} // namespace rocks
