#include "OneEuroMath.h"
#include "OneEuroRotationFilter.h"

#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

// 이보다 작은 각에서는 사인을 각으로 본다.
constexpr double SmallHalfAngle = 1.0e-8;

// from에서 to로 가는 짧은 쪽의 회전을, 축에 각의 절반을 곱한 벡터로 나타낸 것이다.
Vec3d HalfTurnBetween(const Quatd& from, const Quatd& to) noexcept {
    const Quatd turn = to * from.Conjugate();
    const double side = turn.w < 0.0 ? -1.0 : 1.0;
    const Vec3d axis = Vec3d(turn.x, turn.y, turn.z) * side;
    const double sine = axis.Length();
    return sine < SmallHalfAngle ? axis : axis * (math::Atan2(sine, turn.w * side) / sine);
}

Quatd TurnOf(const Vec3d& half) noexcept {
    const double angle = half.Length();
    const Vec3d axis = angle < SmallHalfAngle ? half : half * (math::Sin(angle) / angle);
    return Quatd(axis.x, axis.y, axis.z, math::Cos(angle));
}

} // namespace

Quatd OneEuroRotationFilter::Update(const Quatd& rotation, double deltaSeconds,
                                    const OneEuroSettings& settings) noexcept {
    if (deltaSeconds <= 0.0) {
        return isStarted_ ? filtered_ : rotation;
    }

    if (!isStarted_) {
        isStarted_ = true;
        filtered_ = rotation;
        raw_ = rotation;
        return rotation;
    }

    const double frame = one_euro::FrameOf(deltaSeconds);
    const Vec3d halfSpeed = HalfTurnBetween(raw_, rotation) * (1.0 / frame);
    raw_ = rotation;
    halfSpeed_ =
        Lerp(halfSpeed_, halfSpeed,
             one_euro::LowPassWeight(
                 one_euro::LimitFrequency(settings.velocityCutoffFrequency, frame), frame));
    const double cutoff = one_euro::LimitFrequency(settings.cutoffFrequency, frame) +
                          settings.responsiveness * 2.0 * halfSpeed_.Length();
    const Vec3d step =
        HalfTurnBetween(filtered_, rotation) * one_euro::LowPassWeight(cutoff, frame);
    filtered_ = ik_math::Renormalize(TurnOf(step) * filtered_);
    return filtered_;
}

} // namespace rocks
