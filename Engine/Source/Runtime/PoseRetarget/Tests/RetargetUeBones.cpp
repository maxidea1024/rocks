#include "RetargetUeBones.h"

#include <Core/Math/MathUtility.h>

namespace rocks::retarget_test {

namespace {

// FQuat::Log와 Exp다. 실수부는 쓰지 않는다.
Vec3d LogOf(const Quatd& rotation) noexcept {
    const Quatd turn =
        rotation.w < 0.0 ? Quatd(-rotation.x, -rotation.y, -rotation.z, -rotation.w) : rotation;
    const Vec3d axis(turn.x, turn.y, turn.z);
    if (math::Abs(turn.w) < 1.0) {
        const double angle = math::Acos(turn.w);
        const double sine = math::Sin(angle);
        if (math::Abs(sine) >= 1.0e-8) {
            return axis * (angle / sine);
        }
    }

    return axis;
}

Quatd ExpOf(const Vec3d& half) noexcept {
    const double angle = half.Length();
    const double sine = math::Sin(angle);
    const Vec3d axis = math::Abs(sine) >= 1.0e-8 ? half * (sine / angle) : half;
    return Quatd(axis.x, axis.y, axis.z, math::Cos(angle));
}

double WeightOf(double deltaTime, double frequency) noexcept {
    const double omega = 2.0 * math::Pi<double> * frequency;
    return (omega * deltaTime) / (1.0 + omega * deltaTime);
}

Transform3d Placed(const Quatd& rotation, const Vec3d& translation) noexcept {
    return Transform3d(rotation, translation, Vec3d::One());
}

} // namespace

Transform3d PinBoneLikeUe(const UePinInput& input, const PinBoneSettings& settings) noexcept {
    const Transform3d localFrom = input.fromRest.RelativeToDiscardShear(input.fromParentRest);
    const Transform3d localTo = input.toRest.RelativeToDiscardShear(input.toParentRest);
    // UE의 기준 길이는 부모의 크기로 나눈 것이다. 크기가 1일 때 component 길이와 같다.
    const double fromLength = localFrom.translation.Length();
    const double toLength = localTo.translation.Length();
    const Vec3d bone = input.from.translation - input.fromParent.translation;
    const double length = bone.Length();
    const Vec3d direction = bone * (1.0 / length);
    Vec3d position = input.from.translation;
    switch (settings.translationMode) {
    case PinTranslationMode::Position:
        break;
    case PinTranslationMode::PositionWithOffset:
        position = Transform3d::MultiplyDiscardShear(
                       input.toRest.RelativeToDiscardShear(input.fromRest), input.from)
                       .translation;
        break;
    case PinTranslationMode::BoneVector:
        position = input.toParent.translation + bone;
        break;
    case PinTranslationMode::BoneVectorAddLength:
        position = input.toParent.translation + direction * (length + toLength - fromLength);
        break;
    case PinTranslationMode::BoneVectorScaleLength:
        position = input.toParent.translation + direction * (toLength * (length / fromLength));
        break;
    }

    const Quatd rotation =
        settings.rotationMode == PinRotationMode::Rotation
            ? input.from.rotation
            : input.from.rotation * input.fromRest.rotation.Conjugate() * input.toRest.rotation;
    const Transform3d global = Placed(settings.globalRotationOffset, Vec3d(settings.globalOffset));
    const Transform3d own = Placed(settings.localRotationOffset, Vec3d(settings.localOffset));
    Transform3d made = Transform3d::MultiplyDiscardShear(
        own, Transform3d::MultiplyDiscardShear(Placed(rotation, position), global));
    made.scale = input.from.scale * Vec3d(settings.scaleOffset);
    if (!settings.copiesTranslation) {
        made.translation = input.to.translation;
    }

    if (!settings.copiesRotation) {
        made.rotation = input.to.rotation;
    }

    if (!settings.copiesScale || settings.fromSide == RetargetSide::Source) {
        made.scale = input.to.scale;
    }

    return made;
}

Quatd UeOneEuroRotation::Update(const Quatd& target, double deltaTime, double cutoffFrequency,
                                double responsiveness, double velocityCutoffFrequency) noexcept {
    if (isFirstRun) {
        previous = target;
        previousRaw = target;
        previousHalfVelocity = Vec3d::Zero();
        isFirstRun = false;
        return target;
    }

    const double delta = math::Clamp(deltaTime, 1.0 / 240.0, 1.0 / 15.0);
    const double highest = 0.5 / delta;
    const Vec3d halfVelocity = LogOf(target * previousRaw.Conjugate()) * (1.0 / delta);
    previousRaw = target;
    const double velocityAlpha = WeightOf(delta, math::Min(velocityCutoffFrequency, highest));
    previousHalfVelocity += (halfVelocity - previousHalfVelocity) * velocityAlpha;
    const double speed = 2.0 * previousHalfVelocity.Length();
    const double cutoff = math::Min(cutoffFrequency, highest) + responsiveness * speed;
    const Vec3d step = LogOf(target * previous.Conjugate()) * WeightOf(delta, cutoff);
    auto made = (ExpOf(step) * previous).TryNormalize();
    previous = made ? made.Value() : Quatd::Identity();
    return previous;
}

} // namespace rocks::retarget_test
