#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpWindowProblem.h>

// 뜻대로 되지 않는 구간을 찾는다(Docs/Design/MotionWarping 2.1절).
namespace rocks {

namespace motion_warp_window_problem {

bool HasRootMotion(const AnimationCompositionData& composition,
                   const MotionWarpWindow& window) noexcept {
    if (composition.tracks.IsEmpty()) {
        return false;
    }

    for (const AnimationCompositionPlacedSegment& segment : composition.tracks[0].segments) {
        const bool touched = segment.start < static_cast<double>(window.end) &&
                             segment.start + segment.length > static_cast<double>(window.start);
        if (touched && composition.clips[segment.clip].data->rootMotion.enable) {
            return true;
        }
    }

    return false;
}

} // namespace motion_warp_window_problem

float FindMotionWarpMotionEnd(const AnimationCompositionData& composition, double rate,
                              bool autoBlendOut) noexcept {
    const double speed = math::Abs(rate);
    if (!autoBlendOut || !(speed > 0.0) || composition.sections.IsEmpty()) {
        return composition.length;
    }

    const AnimationCompositionSection& last = composition.sections[composition.sections.Size() - 1];
    AnimationCompositionEnd end;
    end.endedAt = static_cast<double>(composition.length) / speed;
    end.lastSectionAt = static_cast<double>(last.startTime) / speed;
    const AnimationCompositionBlendOutTime blendOut = FindAnimationCompositionBlendOut(
        end, composition.blendOut.time, composition.blendOutTriggerTime);
    return math::Min(static_cast<float>(blendOut.startTime * speed), composition.length);
}

MotionWarpWindowProblem FindMotionWarpWindowProblem(const AnimationCompositionData& composition,
                                                    const MotionWarpWindow& window,
                                                    float motionEnd) noexcept {
    if (!motion_warp_window_problem::HasRootMotion(composition, window)) {
        return MotionWarpWindowProblem::NoRootMotion;
    }

    // 배율만 곱하는 구간에는 닿을 목표가 없다.
    const bool endsLate = window.warp != nullptr &&
                          static_cast<double>(window.end) >
                              static_cast<double>(motionEnd) + AnimationCompositionTimeTolerance;
    return endsLate ? MotionWarpWindowProblem::EndsAfterMotion : MotionWarpWindowProblem::None;
}

} // namespace rocks
