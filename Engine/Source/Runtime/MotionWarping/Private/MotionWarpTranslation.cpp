#include "MotionWarpPaceShare.h"

#include <Core/Math/MathUtility.h>

// 이동을 목표에 맞춘다(Docs/Design/MotionWarping 3.3, 3.8절).
namespace rocks {

namespace motion_warp_translation {

// 애니메이션의 움직임에 맞춰 고치는 빠르기인지다. 속도의 상한은 이때만 뜻이 있다.
bool FollowsAnimation(const MotionWarpPace& pace, bool follows) noexcept {
    return pace.source == MotionWarpPaceSource::PathLength ||
           (pace.source == MotionWarpPaceSource::Automatic && follows);
}

} // namespace motion_warp_translation

Vec3 WarpTranslation(const MotionWarpStep& step, const Vec3d& goal,
                     const MotionWarpPiece& piece) noexcept {
    using motion_warp_translation::FollowsAnimation;
    const MotionWarpEventSettings& settings = *step.window.warp;
    const MotionWarpWindowState& state = step.state;
    const MotionWarpFrame& frame = piece.frame;
    const auto measured = [&](const Vec3d& translation) noexcept {
        return frame.Measured(translation, settings.ignoreHeight);
    };
    const Vec3d moved = measured(frame.ToWorld(Vec3d(piece.motion.translation)));
    const Vec3d remaining = measured(frame.ToWorld(Vec3d(piece.remaining.translation)));
    const Vec3d error = measured(goal - frame.Location()) - remaining;
    const double share =
        TranslationShare(step, settings.translationPace, state.followsMotion, piece);
    Vec3d correction = error * share;
    bool followsAnimation = FollowsAnimation(settings.translationPace, state.followsMotion);
    if (settings.separatesSideways) {
        const Vec3d ahead = state.heading * Dot(error, state.heading);
        correction =
            ahead * share + (error - ahead) * TranslationShare(step, settings.sidewaysPace,
                                                               state.followsSideways, piece);
        followsAnimation =
            followsAnimation || FollowsAnimation(settings.sidewaysPace, state.followsSideways);
    }

    if (settings.maxSpeedRatio > 0.0f && followsAnimation) {
        const Vec3d warped = moved + correction;
        const double length = warped.Length();
        const double limit = moved.Length() * double{settings.maxSpeedRatio};
        if (length > limit) {
            correction = correction - warped * (1.0 - limit / length);
        }
    }

    return Vec3(Vec3d(piece.motion.translation) + frame.ToComponent(correction));
}

} // namespace rocks
