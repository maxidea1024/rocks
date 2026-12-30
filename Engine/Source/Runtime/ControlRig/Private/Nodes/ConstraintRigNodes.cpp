#include "BuiltInRigNodes.h"
#include "RigConstraintParents.h"
#include "RigConstraintWrite.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigConstraintProperties.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigParentConstraintProperties.generated.h>
#include <ControlRig/RigRotationConstraintProperties.generated.h>
#include <ControlRig/RigRotationMixProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigTransformMath.h>

// 다른 요소를 가중으로 따르는 노드다(Docs/Design/ControlRig 13.4절).
namespace rocks::rig_nodes {

namespace constraint_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ParentsPin = RigArrayPin(RigInputPin("Parents", Type::Element));
constexpr RigNodePin WeightsPin = RigArrayPin(RigInputPin("Weights", Type::Float));

constexpr RigNodePin ConstraintPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Child", Type::Element),
    ParentsPin,
    WeightsPin,
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};

constexpr RigNodePin ConstrainedTransformPins[] = {
    RigInputPin("Input", Type::Transform),
    ParentsPin,
    WeightsPin,
    RigOutputPin("Result", Type::Transform),
};

Result<void> ReadConstraint(RigSettingsReader& reader, RigConstraintProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Bool("keepsOffset", out.keepsOffset)
        .Bool("followsX", out.followsX)
        .Bool("followsY", out.followsY)
        .Bool("followsZ", out.followsZ)
        .Finish();
}

Result<void> ReadRotationConstraint(RigSettingsReader& reader,
                                    RigRotationConstraintProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Bool("keepsOffset", out.keepsOffset)
        .Enum("rotationMix", RigRotationMix::Shortest, out.rotationMix)
        .Bool("followsX", out.followsX)
        .Bool("followsY", out.followsY)
        .Bool("followsZ", out.followsZ)
        .Enum("rotationOrder", RigRotationOrder::ZYX, out.rotationOrder)
        .Finish();
}

Result<void> ReadParentConstraint(RigSettingsReader& reader,
                                  RigParentConstraintProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Bool("keepsOffset", out.keepsOffset)
        .Enum("rotationMix", RigRotationMix::Shortest, out.rotationMix)
        .Bool("followsTranslationX", out.followsTranslationX)
        .Bool("followsTranslationY", out.followsTranslationY)
        .Bool("followsTranslationZ", out.followsTranslationZ)
        .Bool("followsRotationX", out.followsRotationX)
        .Bool("followsRotationY", out.followsRotationY)
        .Bool("followsRotationZ", out.followsRotationZ)
        .Enum("rotationOrder", RigRotationOrder::ZYX, out.rotationOrder)
        .Bool("followsScaleX", out.followsScaleX)
        .Bool("followsScaleY", out.followsScaleY)
        .Bool("followsScaleZ", out.followsScaleZ)
        .Finish();
}

Result<void> ReadRotationMix(RigSettingsReader& reader, RigRotationMixProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Enum("rotationMix", RigRotationMix::Shortest, out.rotationMix)
        .Finish();
}

template <typename Properties>
RigFollowedAxes AxesOf(const Properties& properties) noexcept {
    return RigFollowedAxes{properties.followsX, properties.followsY, properties.followsZ};
}

// ConstraintPins의 입력이다.
struct ConstraintInputs {
    uint32 child = RigHierarchy::NoElement;
    Span<const RigConstraintParent> parents;
    double weight = 0.0;
    RigChildMotion children = RigChildMotion::Follow;
};

// 거짓이면 할 일이 없거나 오류를 알렸다.
bool ReadConstraintInputs(RigNodeContext& context, Inputs inputs, ConstraintInputs& out) noexcept {
    if (!ReadWeight(context, inputs[3], out.weight)) {
        return false;
    }

    out.child = FindPlacedElement(context, inputs[0]);
    if (out.child == RigHierarchy::NoElement) {
        return false;
    }

    out.parents = ReadConstraintParents(context, out.child, inputs[1], inputs[2]);
    out.children = ReadChildMotion(inputs[4]);
    return !out.parents.IsEmpty();
}

RigConstraintWrite WriteOf(const ConstraintInputs& given) noexcept {
    RigConstraintWrite write;
    write.weight = given.weight;
    write.children = given.children;
    return write;
}

// global을 자식의 부모 기준으로 바꾼다. 부모의 크기가 0인 축은 지금 값이다.
Transform3d LocalOf(const RigHierarchy& hierarchy, uint32 child,
                    const Transform3d& global) noexcept {
    return RemoveRigTransform(global, hierarchy.ParentTransform(child),
                              hierarchy.PlacedLocal(child));
}

void ExecuteParent(RigExecutionContext& context, const void* settings, Inputs inputs,
                   Outputs) noexcept {
    ConstraintInputs given;
    if (!ReadConstraintInputs(context, inputs, given)) {
        return;
    }

    const auto& chosen = *static_cast<const RigParentConstraintProperties*>(settings);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const Transform3d start =
        hierarchy.Transform(given.child, RigSpace::Global, RigPoseKind::Initial);
    RigConstraintWrite write = WriteOf(given);
    write.target = LocalOf(
        hierarchy, given.child,
        MixParents(hierarchy, given.parents, start, chosen.keepsOffset, chosen.rotationMix));
    write.translation = RigFollowedAxes{chosen.followsTranslationX, chosen.followsTranslationY,
                                        chosen.followsTranslationZ};
    write.rotation =
        RigFollowedAxes{chosen.followsRotationX, chosen.followsRotationY, chosen.followsRotationZ};
    write.scale = RigFollowedAxes{chosen.followsScaleX, chosen.followsScaleY, chosen.followsScaleZ};
    write.rotationOrder = chosen.rotationOrder;
    WriteConstrained(context, given.child, write);
}

void ExecutePosition(RigExecutionContext& context, const void* settings, Inputs inputs,
                     Outputs) noexcept {
    ConstraintInputs given;
    if (!ReadConstraintInputs(context, inputs, given)) {
        return;
    }

    const auto& chosen = *static_cast<const RigConstraintProperties*>(settings);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const Transform3d space = hierarchy.ParentTransform(given.child);
    const Transform3d firstSpace = hierarchy.ParentTransform(given.child, RigPoseKind::Initial);
    const Vec3d start = hierarchy.PlacedLocal(given.child, RigPoseKind::Initial).translation;
    Vec3d mixed;
    for (const RigConstraintParent& parent : given.parents) {
        Vec3d place = InverseTransformPoint(
            space, hierarchy.Transform(parent.element, RigSpace::Global).translation);
        if (chosen.keepsOffset) {
            const Vec3d first =
                hierarchy.Transform(parent.element, RigSpace::Global, RigPoseKind::Initial)
                    .translation;
            place += start - InverseTransformPoint(firstSpace, first);
        }

        mixed += place * parent.weight;
    }

    RigConstraintWrite write = WriteOf(given);
    // 부모의 크기가 0인 축에서는 지금 값을 둔다.
    write.target.translation =
        KeepZeroScaleAxes(mixed, space.scale, hierarchy.PlacedLocal(given.child).translation);
    write.translation = AxesOf(chosen);
    WriteConstrained(context, given.child, write);
}

void ExecuteRotation(RigExecutionContext& context, const void* settings, Inputs inputs,
                     Outputs) noexcept {
    ConstraintInputs given;
    if (!ReadConstraintInputs(context, inputs, given)) {
        return;
    }

    const auto& chosen = *static_cast<const RigRotationConstraintProperties*>(settings);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const Quatd start =
        hierarchy.Transform(given.child, RigSpace::Global, RigPoseKind::Initial).rotation;
    RigRotationBlend mixed(chosen.rotationMix);
    for (const RigConstraintParent& parent : given.parents) {
        Quatd rotation = hierarchy.Transform(parent.element, RigSpace::Global).rotation;
        if (chosen.keepsOffset) {
            const Quatd first =
                hierarchy.Transform(parent.element, RigSpace::Global, RigPoseKind::Initial)
                    .rotation;
            rotation = rotation * first.Conjugate() * start;
        }

        mixed.Add(rotation, parent.weight);
    }

    RigConstraintWrite write = WriteOf(given);
    write.target =
        LocalOf(hierarchy, given.child, Transform3d(mixed.Mixed(), Vec3d(), Vec3d(1.0, 1.0, 1.0)));
    write.rotation = AxesOf(chosen);
    write.rotationOrder = chosen.rotationOrder;
    WriteConstrained(context, given.child, write);
}

Vec3d MultipliedBy(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

Vec3d DividedBy(const Vec3d& value, const Vec3d& divisor) noexcept {
    return Vec3d(value.x / divisor.x, value.y / divisor.y, value.z / divisor.z);
}

void ExecuteScale(RigExecutionContext& context, const void* settings, Inputs inputs,
                  Outputs) noexcept {
    ConstraintInputs given;
    if (!ReadConstraintInputs(context, inputs, given)) {
        return;
    }

    const auto& chosen = *static_cast<const RigConstraintProperties*>(settings);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const auto scaleIn = [&](uint32 element, RigPoseKind pose) noexcept {
        const Vec3d space = hierarchy.ParentTransform(given.child, pose).scale;
        const Vec3d scale = hierarchy.Transform(element, RigSpace::Global, pose).scale;
        return DividedBy(SafeScale(scale), SafeScale(space));
    };
    RigScaleBlend mixed(true);
    for (const RigConstraintParent& parent : given.parents) {
        // 간격을 지키면 부모마다 Initial에서 몇 배가 되었는지를 섞는다. 자식의 처음 크기는 부모마다
        // 같으므로 마지막에 한 번 곱한다. 처음 크기가 0이어도 그대로 0이다.
        Vec3d scale = scaleIn(parent.element, RigPoseKind::Current);
        if (chosen.keepsOffset) {
            scale = DividedBy(scale, scaleIn(parent.element, RigPoseKind::Initial));
        }

        mixed.Add(scale, parent.weight);
    }

    RigConstraintWrite write = WriteOf(given);
    write.target.scale = mixed.Mixed();
    if (chosen.keepsOffset) {
        write.target.scale = MultipliedBy(
            write.target.scale, hierarchy.PlacedLocal(given.child, RigPoseKind::Initial).scale);
    }

    write.scale = AxesOf(chosen);
    WriteConstrained(context, given.child, write);
}

void EvaluateConstrainedTransform(RigNodeContext& context, const void* settings, Inputs inputs,
                                  Outputs outputs) noexcept {
    Transform3d start;
    if (!ReadTransform(context, inputs[0].Get<Transform3d>(), start)) {
        return;
    }

    const Span<const RigConstraintParent> parents =
        ReadConstraintParents(context, RigHierarchy::NoElement, inputs[1], inputs[2]);
    const RigRotationMix mix = static_cast<const RigRotationMixProperties*>(settings)->rotationMix;
    // 따를 부모가 없으면 받은 자리 그대로다.
    WriteTransform(context,
                   parents.IsEmpty() ? start
                                     : MixParents(context.Hierarchy(), parents, start, true, mix),
                   outputs[0]);
}

template <typename Properties, Result<void> (*Read)(RigSettingsReader&, Properties&) noexcept>
constexpr RigNodeType ConstraintNode(StringView key, StringView displayName, RigExecuteFn execute,
                                     StringView keywords, StringView tooltip) noexcept {
    return WithSettings<Properties, Read>(WithProperties(
        ExecutionNode(key, displayName, "Constraints", ConstraintPins, execute, keywords, tooltip),
        &GeneratedType<Properties>::Schema, nullptr));
}

constexpr RigNodeType Nodes[] = {
    ConstraintNode<RigParentConstraintProperties, &ReadParentConstraint>(
        "Rig.ParentConstraint", "Parent Constraint", &ExecuteParent,
        "Attach Follow Space Switch Maintain Offset",
        "Moves Child as if it were attached to a weighted blend of Parents. Child keeps its real "
        "parent. Leave Weights empty to follow every parent equally."),
    ConstraintNode<RigConstraintProperties, &ReadConstraint>(
        "Rig.PositionConstraint", "Position Constraint", &ExecutePosition,
        "Point Translation Location Follow Maintain Offset",
        "Moves Child with the positions of Parents and keeps its rotation and scale. With Keep "
        "Offset, Child keeps the distance it has in the initial pose."),
    ConstraintNode<RigRotationConstraintProperties, &ReadRotationConstraint>(
        "Rig.RotationConstraint", "Rotation Constraint", &ExecuteRotation,
        "Orient Follow Twist Maintain Offset",
        "Rotates Child with Parents and keeps its position and scale."),
    ConstraintNode<RigConstraintProperties, &ReadConstraint>(
        "Rig.ScaleConstraint", "Scale Constraint", &ExecuteScale, "Size Follow Maintain Offset",
        "Scales Child with Parents and keeps its position and rotation."),
    WithSettings<RigRotationMixProperties, &ReadRotationMix>(WithProperties(
        PureNode("Rig.ConstrainedTransform", "Constrained Transform", "Constraints",
                 ConstrainedTransformPins, &EvaluateConstrainedTransform,
                 "Parent Constraint Math Attach Follow",
                 "Returns the global transform that something at Input in the initial pose would "
                 "have if it followed Parents. Nothing is changed."),
        &GeneratedType<RigRotationMixProperties>::Schema, nullptr)),
};

} // namespace

} // namespace constraint_rig_nodes_file

Span<const RigNodeType> ConstraintNodes() noexcept {
    return constraint_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
