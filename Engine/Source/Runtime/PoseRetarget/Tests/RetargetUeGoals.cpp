#include "RetargetUeGoals.h"

#include <Core/Math/MathUtility.h>

namespace rocks::retarget_test {

namespace {

constexpr double KindaSmallGoal = 1.0e-4;

Quatd FastLerpGoal(const Quatd& from, const Quatd& to, double alpha) noexcept {
    const double keep = (1.0 - alpha) * (Dot(from, to) >= 0.0 ? 1.0 : -1.0);
    const Quatd mixed(from.x * keep + to.x * alpha, from.y * keep + to.y * alpha,
                      from.z * keep + to.z * alpha, from.w * keep + to.w * alpha);
    auto normalized = mixed.TryNormalize();
    return normalized ? normalized.Value() : from;
}

Vec3d LerpEach(const Vec3d& from, const Vec3d& to, const Vec3d& weight) noexcept {
    return Vec3d(from.x + (to.x - from.x) * weight.x, from.y + (to.y - from.y) * weight.y,
                 from.z + (to.z - from.z) * weight.z);
}

} // namespace

UeGoalInput::UeGoalInput(IkScene& scene, const Limb& limb) noexcept {
    const Array<Transform3d> reference = scene.source.ComponentOf(scene.source.reference.View());
    const Array<Transform3d> now = scene.SourceNow();
    const Array<Transform3d> target0 = scene.target.ComponentOf(scene.target.reference.View());
    const uint32 start = scene.source.Find(limb.start);
    const uint32 end = scene.source.Find(limb.end);
    sourceStart0 = reference[start];
    sourceEnd0 = reference[end];
    sourceStart = now[start];
    sourceEnd = now[end];
    const uint32 targetFirst = scene.target.Find(limb.start);
    const uint32 targetLast = scene.target.Find(limb.end);
    targetStart0 = target0[targetFirst];
    targetEnd0 = target0[targetLast];
    targetStart = scene.before[targetFirst];
    targetEnd = scene.before[targetLast];
    pelvisDelta = scene.seen.pelvis.correction;
    affectIk = scene.seen.pelvis.ikFollow;
}

UeGoal MakeChainGoalLikeUe(const UeGoalInput& input, const ChainGoalSettings& settings) noexcept {
    UeGoal goal;
    const Quatd delta = input.sourceEnd.rotation * input.sourceEnd0.rotation.Conjugate();
    goal.rotation = delta * input.targetEnd0.rotation;
    const double toSource = static_cast<double>(settings.blendToSource);
    const double rotationBlend = toSource * static_cast<double>(settings.blendToSourceRotation);
    if (rotationBlend > KindaSmallGoal) {
        goal.rotation = FastLerpGoal(goal.rotation, input.sourceEnd.rotation, rotationBlend);
    }

    goal.rotation = goal.rotation * settings.rotationOffset;

    const Vec3d chain = input.sourceEnd.translation - input.sourceStart.translation;
    const double sourceLength =
        (input.sourceStart0.translation - input.sourceEnd0.translation).Length();
    const double targetLength =
        (input.targetStart0.translation - input.targetEnd0.translation).Length();
    const Vec3d normalized = chain * (1.0 / sourceLength);
    const Vec3d root =
        input.targetStart.translation - input.pelvisDelta * (Vec3d::One() - input.affectIk);
    goal.position = root + normalized * targetLength;

    const double positionBlend = toSource * static_cast<double>(settings.blendToSourceTranslation);
    if (positionBlend > KindaSmallGoal) {
        Vec3d source = input.sourceEnd.translation;
        if (settings.appliesPelvisOffset) {
            source += input.pelvisDelta * input.affectIk;
        }

        goal.position =
            LerpEach(goal.position, source, Vec3d(settings.blendToSourceWeights) * positionBlend);
    }

    goal.position += Vec3d(settings.offset);
    goal.position += goal.rotation.RotateVector(Vec3d(settings.localOffset));
    goal.position.z *= static_cast<double>(settings.scaleVertical);
    goal.position = root + (goal.position - root) * static_cast<double>(settings.extension);
    return goal;
}

void BlendGoalToSourceLikeUe(const UeGoalInput& input, double alpha,
                             const BlendToSourceGoalSettings& settings, UeGoal& goal) noexcept {
    const double blend = static_cast<double>(settings.blendToSource);
    if (blend <= KindaSmallGoal) {
        return;
    }

    const double positionAlpha = blend * static_cast<double>(settings.translationAlpha) * alpha;
    const Vec3d source =
        input.sourceEnd.translation +
        input.pelvisDelta * input.affectIk * static_cast<double>(settings.pelvisOffsetAlpha);
    goal.position =
        LerpEach(goal.position, source, Vec3d(settings.translationWeights) * positionAlpha);

    const double rotationAlpha = alpha * static_cast<double>(settings.rotationAlpha) * blend;
    const Quatd delta = input.sourceEnd.rotation * input.sourceEnd0.rotation.Conjugate();
    goal.rotation = FastLerpGoal(goal.rotation, delta * input.targetEnd0.rotation, rotationAlpha);
}

void OffsetGoalLikeUe(const OffsetGoalStepSettings& whole, const OffsetGoalSettings& settings,
                      UeGoal& goal) noexcept {
    const double alpha = static_cast<double>(settings.alpha) * static_cast<double>(whole.alpha);
    Quatd rotation = settings.globalRotationOffset * goal.rotation;
    rotation = rotation * settings.localRotationOffset;
    goal.rotation =
        FastLerpGoal(goal.rotation, rotation, alpha * static_cast<double>(whole.rotationAlpha));
    Vec3d position = goal.position;
    position += Vec3d(settings.globalOffset);
    position += goal.rotation.RotateVector(Vec3d(settings.localOffset));
    const double positionAlpha = alpha * static_cast<double>(whole.translationAlpha);
    goal.position = goal.position + (position - goal.position) * positionAlpha;
}

void ScaleGoalLikeUe(const UeGoalInput& input, double alpha, const ScaleGoalSettings& settings,
                     UeGoal& goal) noexcept {
    Vec3d position = goal.position;
    position.x *= static_cast<double>(settings.scaleHorizontal);
    position.y *= static_cast<double>(settings.scaleHorizontal);
    position.z *= static_cast<double>(settings.scaleVertical);
    const Vec3d start = input.targetStart.translation;
    position = start + (position - start) * static_cast<double>(settings.scaleAlongChain);
    goal.position = goal.position + (position - goal.position) * alpha;
}

} // namespace rocks::retarget_test
