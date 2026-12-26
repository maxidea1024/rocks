#include "MotionWarpPiece.h"

#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Core/Math/MathUtility.h>

// 이동을 목표에 맞춘다(Docs/Design/MotionWarping 2.3절, 3.3절).
namespace rocks {

namespace motion_warp_translation {

// 이보다 짧은 이동은 없는 것으로 본다(cm — UE RootMotionThreshold).
constexpr double MinTranslation = 2.0e-4;
// 순이동이 지나간 길이의 이 비율보다 짧으면 움직임을 따라 나누지 않는다.
constexpr double MinStraightness = 0.25;
constexpr uint32 PathSamples = 16;

// 시작한 자리부터 지난 비율을 곡선으로 바꾼다. 결과는 0–1이다.
double Eased(const MotionWarpStep& step, float time) noexcept {
    const MotionWarpEventSettings& settings = *step.window.warp;
    const float length = step.window.end - step.state.startedAt;
    const float value =
        EvaluateBlendEasing(settings.addedTranslationEasing, (time - step.state.startedAt) / length,
                            &settings.addedTranslationCurve);
    return math::Clamp(double{value}, 0.0, 1.0);
}

// 남은 오차 가운데 이 조각에서 고칠 비율이다(0–1). 1이면 이 조각에서 오차가 없어진다.
double CorrectedShare(const MotionWarpStep& step, const MotionWarpPiece& piece, const Vec3d& moved,
                      const Vec3d& remaining) noexcept {
    if (piece.end >= step.window.end) {
        return 1.0;
    }

    if (!step.state.followsMotion) {
        const double before = Eased(step, piece.begin);
        return before >= 1.0
                   ? 1.0
                   : math::Clamp((Eased(step, piece.end) - before) / (1.0 - before), 0.0, 1.0);
    }

    const double squared = remaining.LengthSquared();
    if (squared < MinTranslation * MinTranslation) {
        // 애니메이션이 구간의 끝보다 먼저 멈췄다. 남은 시간에 나눈다.
        return double{piece.end - piece.begin} / double{step.window.end - piece.begin};
    }

    return math::Clamp(Dot(moved, remaining) / squared, 0.0, 1.0);
}

} // namespace motion_warp_translation

MotionWarpGoal FindMotionWarpGoal(const MotionWarpStep& step, const MotionWarpAnimation& animation,
                                  const MotionWarpFrame& frame) noexcept {
    const MotionWarpEventSettings& settings = *step.window.warp;
    const Transform3f& rootFromPoint = step.state.rootFromPoint;
    const Quatd mesh = step.target.rotation * frame.MeshFromActor();
    MotionWarpGoal goal;
    goal.rotation = mesh * Quatd(rootFromPoint.rotation);
    goal.location =
        step.target.location + mesh.RotateVector(frame.Scale() * Vec3d(rootFromPoint.translation));
    if (settings.arriveAtAnimationEnd && animation.MotionEnd() > step.window.end) {
        const Transform3f after = animation.ExtractMotion(step.window.end, animation.MotionEnd());
        goal.turnAfter = Quatd(after.rotation);
        goal.rotation = goal.rotation * goal.turnAfter.Conjugate();
        goal.location =
            goal.location - goal.rotation.RotateVector(frame.Scale() * Vec3d(after.translation));
    }

    if (!settings.alignFeet) {
        goal.location =
            goal.location + frame.Up() * Dot(frame.Location() - frame.ActorLocation(), frame.Up());
    }

    goal.rotation = NormalizedRotation(goal.rotation);
    return goal;
}

bool FollowsMotion(const MotionWarpStep& step, const MotionWarpAnimation& animation,
                   const MotionWarpFrame& frame, float begin) noexcept {
    using namespace motion_warp_translation;
    const bool ignoresHeight = step.window.warp->ignoreHeight;
    const auto at = [&](uint32 sample) noexcept {
        return sample == PathSamples
                   ? step.window.end
                   : begin + (step.window.end - begin) * static_cast<float>(sample) /
                                 static_cast<float>(PathSamples);
    };
    Vec3d net;
    double length = 0.0;
    Quatd turned = Quatd::Identity();
    for (uint32 sample = 0; sample < PathSamples; ++sample) {
        const Transform3f piece = animation.ExtractMotion(at(sample), at(sample + 1));
        Vec3d moved = frame.ToWorld(turned.RotateVector(Vec3d(piece.translation)));
        moved = ignoresHeight ? frame.WithoutHeight(moved) : moved;
        net = net + moved;
        length += moved.Length();
        turned = NormalizedRotation(turned * Quatd(piece.rotation));
    }

    const double distance = net.Length();
    return distance > MinTranslation && distance >= length * MinStraightness;
}

Vec3 WarpTranslation(const MotionWarpStep& step, const MotionWarpGoal& goal,
                     const MotionWarpPiece& piece) noexcept {
    using namespace motion_warp_translation;
    const MotionWarpEventSettings& settings = *step.window.warp;
    const MotionWarpFrame& frame = piece.frame;
    const auto measured = [&](const Vec3d& translation) noexcept {
        return settings.ignoreHeight ? frame.WithoutHeight(translation) : translation;
    };
    const Vec3d moved = measured(frame.ToWorld(Vec3d(piece.motion.translation)));
    const Vec3d remaining = measured(frame.ToWorld(Vec3d(piece.remaining.translation)));
    const Vec3d error = measured(goal.location - frame.Location()) - remaining;
    Vec3d correction = error * CorrectedShare(step, piece, moved, remaining);
    if (settings.maxSpeedRatio > 0.0f && step.state.followsMotion) {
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
