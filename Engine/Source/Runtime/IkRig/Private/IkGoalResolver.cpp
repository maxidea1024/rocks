#include <Core/Math/MathUtility.h>
#include <IkRig/IkGoalResolver.h>

namespace rocks {

namespace {

Vec3d GoalComponentPosition(const IkGoal& goal, const Transform3d& bone,
                            const Transform3d& componentToWorld) noexcept {
    switch (goal.positionSpace) {
    case IkGoalSpace::Component:
        return goal.position;
    case IkGoalSpace::Additive:
        return bone.translation + goal.position;
    case IkGoalSpace::World: {
        auto position = componentToWorld.TryInverseTransformPoint(goal.position);
        return position ? position.Value() : bone.translation;
    }
    }

    return bone.translation;
}

Quatd GoalComponentRotation(const IkGoal& goal, const Transform3d& bone,
                            const Transform3d& componentToWorld) noexcept {
    auto normalized = goal.rotation.TryNormalize();
    if (!normalized) {
        return bone.rotation;
    }

    switch (goal.rotationSpace) {
    case IkGoalSpace::Component:
        return normalized.Value();
    case IkGoalSpace::Additive:
        return normalized.Value() * bone.rotation;
    case IkGoalSpace::World:
        return componentToWorld.rotation.Conjugate() * normalized.Value();
    }

    return bone.rotation;
}

} // namespace

bool IsValidIkGoal(const IkGoal& goal) noexcept {
    return goal.position.IsFinite() && goal.rotation.TryNormalize().IsOk() &&
           math::IsFinite(goal.positionAlpha) && math::IsFinite(goal.rotationAlpha);
}

IkResolvedGoal ResolveIkGoal(const IkGoal& goal, uint32 bone, int32 sourceBone,
                             const Transform3d& componentToWorld, const IkPose& pose) noexcept {
    IkResolvedGoal resolved;
    if (!pose.IsEvaluated(bone)) {
        return resolved;
    }

    const Transform3d& input = pose.Component(bone);
    resolved.isEnabled = goal.isEnabled;
    resolved.position = input.translation;
    resolved.rotation = input.rotation;
    resolved.targetPosition = input.translation;
    resolved.targetRotation = input.rotation;
    Transform3d target = input;
    if (sourceBone >= 0 && pose.IsEvaluated(static_cast<uint32>(sourceBone))) {
        target = pose.Component(static_cast<uint32>(sourceBone));
    } else if (goal.sourceBone == Name{}) {
        target.translation = GoalComponentPosition(goal, input, componentToWorld);
        target.rotation = GoalComponentRotation(goal, input, componentToWorld);
    } else {
        return resolved;
    }

    resolved.targetPosition = target.translation;
    resolved.targetRotation = target.rotation;
    const double positionAlpha = math::Clamp(static_cast<double>(goal.positionAlpha), 0.0, 1.0);
    const double rotationAlpha = math::Clamp(static_cast<double>(goal.rotationAlpha), 0.0, 1.0);
    // 비율이 0이면 본의 값이 비트까지 그대로여야 솔버가 고칠 것이 없다고 본다.
    if (positionAlpha > 0.0) {
        resolved.position = Lerp(input.translation, target.translation, positionAlpha);
    }

    if (rotationAlpha > 0.0) {
        resolved.rotation = Slerp(input.rotation, target.rotation, rotationAlpha);
    }

    return resolved;
}

} // namespace rocks
