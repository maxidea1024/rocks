#include "MotionWarpPaceShare.h"

#include <Core/Math/MathUtility.h>

// 이동을 목표에 맞춘다(Docs/Design/MotionWarping 3.3, 3.8절).
namespace rocks {

namespace motion_warp_translation {

// 자리가 이만큼(초)까지 다르면 이어서 재생한 것이다.
constexpr float SameTime = 1.0e-4f;

// 애니메이션의 움직임에 맞춰 고치는 빠르기인지다. 속도의 상한은 이때만 뜻이 있다.
bool FollowsAnimation(const MotionWarpPace& pace, bool follows) noexcept {
    return pace.source == MotionWarpPaceSource::PathLength ||
           (pace.source == MotionWarpPaceSource::Automatic && follows);
}

// error 가운데 이 조각에서 고칠 만큼이다. displaced는 그 가운데 밀려나서 생긴 만큼이고, 아직 고치지
// 않은 것을 left에 더한다.
Vec3d CorrectionOf(const MotionWarpStep& step, const MotionWarpPace& pace, bool follows,
                   const MotionWarpPiece& piece, const Vec3d& error, const Vec3d& displaced,
                   Vec3d& left) noexcept {
    const double share = TranslationShare(step, pace, follows, piece);
    if (!SpreadsDisplacement(step, pace, piece)) {
        return error * share;
    }

    const double spread = double{piece.end - piece.begin} / double{step.window.end - piece.begin};
    left = left + displaced * (1.0 - spread);
    return (error - displaced) * share + displaced * spread;
}

} // namespace motion_warp_translation

Vec3 WarpTranslation(MotionWarpStep& step, const Vec3d& goal,
                     const MotionWarpPiece& piece) noexcept {
    using namespace motion_warp_translation;
    const MotionWarpEventSettings& settings = *step.window.warp;
    MotionWarpWindowState& state = step.state;
    const MotionWarpFrame& frame = piece.frame;
    const auto measured = [&](const Vec3d& translation) noexcept {
        return frame.Measured(translation, settings.ignoreHeight);
    };
    const Vec3d moved = measured(frame.ToWorld(Vec3d(piece.motion.translation)));
    const Vec3d remaining = measured(frame.ToWorld(Vec3d(piece.remaining.translation)));
    const Vec3d error = measured(goal - frame.Location()) - remaining;
    // 재생이 건너뛰었으면 남은 오차가 모두 밀려난 것이다.
    const Vec3d displaced =
        math::Abs(piece.begin - state.evaluatedTo) <= SameTime
            ? state.displaced + measured(state.expectedLocation - frame.Location())
            : error;
    const auto correct = [&](const MotionWarpPace& pace, bool follows, const Vec3d& part,
                             const Vec3d& displacedPart, Vec3d& left) noexcept {
        return CorrectionOf(step, pace, follows, piece, part, displacedPart, left);
    };
    Vec3d left;
    Vec3d correction;
    bool followsAnimation = FollowsAnimation(settings.translationPace, state.followsMotion);
    if (settings.separatesSideways) {
        const Vec3d ahead = state.heading * Dot(error, state.heading);
        const Vec3d displacedAhead = state.heading * Dot(displaced, state.heading);
        correction =
            correct(settings.translationPace, state.followsMotion, ahead, displacedAhead, left) +
            correct(settings.sidewaysPace, state.followsSideways, error - ahead,
                    displaced - displacedAhead, left);
        followsAnimation =
            followsAnimation || FollowsAnimation(settings.sidewaysPace, state.followsSideways);
    } else {
        correction = correct(settings.translationPace, state.followsMotion, error, displaced, left);
    }

    // 속도의 상한이나 배율 구간이 줄인 만큼도 다음 조각에서 밀려난 것으로 본다.
    state.displaced = left;
    state.expectedLocation =
        frame.Location() + frame.ToWorld(Vec3d(piece.motion.translation)) + correction;
    state.evaluatedTo = piece.end;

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
