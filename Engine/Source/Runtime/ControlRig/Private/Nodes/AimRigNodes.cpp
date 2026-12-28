#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigConstraintParents.h"
#include "RigConstraintWrite.h"
#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigAimConstraintProperties.generated.h>
#include <ControlRig/RigAimProperties.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigTransformMath.h>

// 축을 목표로 돌리는 노드다(Docs/Design/ControlRig 13.5절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitZ(0.0, 0.0, 1.0);

constexpr RigNodePin TargetPin = RigInputPin("Target", Type::Vec3);
constexpr RigNodePin TargetSpacePin =
    Labeled(RigInputPin("TargetSpace", Type::Element), "Target Space");
constexpr RigNodePin UpPin = RigInputPin("Up", Type::Vec3, UnitZ);
constexpr RigNodePin UpSpacePin = Labeled(RigInputPin("UpSpace", Type::Element), "Up Space");
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");

constexpr RigNodePin PrimaryAxisPin =
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, UnitX), "Primary Axis");
constexpr RigNodePin PrimaryWeightPin =
    Labeled(RigInputPin("PrimaryWeight", Type::Float, 1.0), "Primary Weight");
constexpr RigNodePin SecondaryAxisPin =
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3, UnitZ), "Secondary Axis");
constexpr RigNodePin SecondaryWeightPin =
    Labeled(RigInputPin("SecondaryWeight", Type::Float, 1.0), "Secondary Weight");

constexpr RigNodePin AimPins[] = {RigExecuteInputPin(), RigInputPin("Item", Type::Element)};
constexpr RigNodePin AimTransformPins[] = {RigInputPin("Value", Type::Transform)};
constexpr RigNodePin ConstraintPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Child", Type::Element),
    RigArrayPin(RigInputPin("Parents", Type::Element)),
    RigArrayPin(RigInputPin("Weights", Type::Float)),
    Labeled(RigInputPin("AimAxis", Type::Vec3, UnitX), "Aim Axis"),
    Labeled(RigInputPin("UpAxis", Type::Vec3, UnitZ), "Up Axis"),
};

Result<void> ReadAimProperties(nodegraph::NodePropertyReader& properties,
                               RigAimProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("targetKind", RigTargetKind::Direction, out.targetKind)
        .Bool("isTargetInSpace", out.isTargetInSpace)
        .Enum("upKind", RigTargetKind::Direction, out.upKind)
        .Bool("isUpInSpace", out.isUpInSpace)
        .Finish();
}

Result<void> ReadAim(RigSettingsReader& reader, RigAimProperties& out) noexcept {
    return ReadAimProperties(reader.Properties(), out);
}

Result<void> ReadConstraintProperties(nodegraph::NodePropertyReader& properties,
                                      RigAimConstraintProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Bool("keepsOffset", out.keepsOffset)
        .Enum("upKind", RigTargetKind::Direction, out.upKind)
        .Bool("isUpInSpace", out.isUpInSpace)
        .Bool("followsX", out.followsX)
        .Bool("followsY", out.followsY)
        .Bool("followsZ", out.followsZ)
        .Enum("rotationOrder", RigRotationOrder::ZYX, out.rotationOrder)
        .Finish();
}

Result<void> ReadConstraint(RigSettingsReader& reader, RigAimConstraintProperties& out) noexcept {
    return ReadConstraintProperties(reader.Properties(), out);
}

// value 핀과, isInSpace면 space 핀을 더한다.
Result<void> AddGoalPins(RigNodePinList& pins, const RigNodePin& value, const RigNodePin& space,
                         bool isInSpace) noexcept {
    auto added = pins.Add(value);
    return added && isInSpace ? pins.Add(space) : Move(added);
}

template <bool IsExecution>
Result<void> DescribeAim(nodegraph::NodePropertyReader& properties, RigNodePinList& pins) noexcept {
    RigAimProperties chosen;
    if (auto read = ReadAimProperties(properties, chosen); !read) {
        return read;
    }

    if (auto added = pins.Add(PrimaryAxisPin); !added) {
        return added;
    }

    if (auto added = AddGoalPins(pins, TargetPin, TargetSpacePin, chosen.isTargetInSpace); !added) {
        return added;
    }

    const RigNodePin middle[] = {PrimaryWeightPin, SecondaryAxisPin};
    if (auto added = AddPins(pins, middle); !added) {
        return added;
    }

    if (auto added = AddGoalPins(pins, UpPin, UpSpacePin, chosen.isUpInSpace); !added) {
        return added;
    }

    const RigNodePin execution[] = {SecondaryWeightPin, WeightPin, MoveChildrenPin,
                                    RigExecuteOutputPin()};
    const RigNodePin pure[] = {SecondaryWeightPin, WeightPin,
                               RigOutputPin("Result", Type::Transform)};
    return IsExecution ? AddPins(pins, execution) : AddPins(pins, pure);
}

Result<void> DescribeConstraint(nodegraph::NodePropertyReader& properties,
                                RigNodePinList& pins) noexcept {
    RigAimConstraintProperties chosen;
    if (auto read = ReadConstraintProperties(properties, chosen); !read) {
        return read;
    }

    if (auto added = AddGoalPins(pins, UpPin, UpSpacePin, chosen.isUpInSpace); !added) {
        return added;
    }

    const RigNodePin last[] = {WeightPin, MoveChildrenPin, RigExecuteOutputPin()};
    return AddPins(pins, last);
}

// 목표의 핀 하나나 둘을 읽고 next를 옮긴다. 거짓이면 오류를 알렸다.
bool ReadGoal(RigNodeContext& context, Inputs inputs, uint32& next, RigTargetKind kind,
              bool isInSpace, RigAimGoal& out) noexcept {
    if (!ReadAimGoal(context, inputs[next++], kind, out)) {
        return false;
    }

    if (!isInSpace) {
        return true;
    }

    const uint32 space = FindPlacedElement(context, inputs[next++]);
    if (space == RigHierarchy::NoElement) {
        return false;
    }

    out = out.PlacedIn(context.Hierarchy().Transform(space, RigSpace::Global));
    return true;
}

// Item이나 Value 다음의 핀을 읽어 value의 회전을 돌린다. 거짓이면 할 일이 없거나 오류를 알렸다.
// next는 Weight 다음 핀의 번호가 된다.
bool Aim(RigNodeContext& context, const RigAimProperties& chosen, Inputs inputs, uint32& next,
         Transform3d& value, double& weight) noexcept {
    RigAimAxes axes;
    RigAimGoal target;
    RigAimGoal up;
    const RigValueView& primaryAxis = inputs[next++];
    if (!ReadGoal(context, inputs, next, chosen.targetKind, chosen.isTargetInSpace, target)) {
        return false;
    }

    const RigValueView& primaryWeight = inputs[next++];
    const RigValueView& secondaryAxis = inputs[next++];
    if (!ReadGoal(context, inputs, next, chosen.upKind, chosen.isUpInSpace, up)) {
        return false;
    }

    const RigValueView& secondaryWeight = inputs[next++];
    if (!ReadWeight(context, inputs[next++], weight) ||
        !ReadAimAxis(context, primaryAxis, axes.primary) ||
        !ReadAimAxis(context, secondaryAxis, axes.secondary)) {
        return false;
    }

    // 가중이 0인 축은 돌리지 않는다. 할 일이 없는 것이 아니다.
    if (!ReadWeight(context, primaryWeight, axes.primaryWeight)) {
        axes.primaryWeight = 0.0;
    }

    if (!ReadWeight(context, secondaryWeight, axes.secondaryWeight)) {
        axes.secondaryWeight = 0.0;
    }

    value.rotation = AimRotation(value.rotation, value.translation, axes, target, up);
    return true;
}

void ExecuteAim(RigExecutionContext& context, const void* settings, Inputs inputs,
                Outputs) noexcept {
    const uint32 item = FindPlacedElement(context, inputs[0]);
    if (item == RigHierarchy::NoElement) {
        return;
    }

    Transform3d target = context.Hierarchy().Transform(item, RigSpace::Global);
    double weight = 0.0;
    uint32 next = 1;
    if (Aim(context, *static_cast<const RigAimProperties*>(settings), inputs, next, target,
            weight)) {
        const RigElementWriter writer(context, RigSpace::Global, RigPoseKind::Current,
                                      ReadChildMotion(inputs[next]));
        writer.WriteBlended(item, target, weight);
    }
}

void EvaluateAimTransform(RigNodeContext& context, const void* settings, Inputs inputs,
                          Outputs outputs) noexcept {
    Transform3d value;
    if (!ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
        return;
    }

    Transform3d target = value;
    double weight = 0.0;
    uint32 next = 1;
    const bool isAimed =
        Aim(context, *static_cast<const RigAimProperties*>(settings), inputs, next, target, weight);
    WriteTransform(context, isAimed ? BlendTransforms(value, target, weight) : value, outputs[0]);
}

// 부모들의 자리를 섞은 것이다.
RigAimGoal MixedPlace(const RigHierarchy& hierarchy, Span<const RigConstraintParent> parents,
                      RigPoseKind pose) noexcept {
    RigAimGoal goal;
    for (const RigConstraintParent& parent : parents) {
        goal.value +=
            hierarchy.Transform(parent.element, RigSpace::Global, pose).translation * parent.weight;
    }

    return goal;
}

// Child, Parents, Weights, Aim Axis, Up Axis, Up, (Up Space), Weight, Move Children의 순서다.
void ExecuteConstraint(RigExecutionContext& context, const void* settings, Inputs inputs,
                       Outputs) noexcept {
    const auto& chosen = *static_cast<const RigAimConstraintProperties*>(settings);
    const uint32 weightPin = chosen.isUpInSpace ? 7 : 6;
    RigConstraintWrite write;
    if (!ReadWeight(context, inputs[weightPin], write.weight)) {
        return;
    }

    const uint32 child = FindPlacedElement(context, inputs[0]);
    RigAimAxes axes;
    RigAimGoal givenUp;
    if (child == RigHierarchy::NoElement || !ReadAimAxis(context, inputs[3], axes.primary) ||
        !ReadAimAxis(context, inputs[4], axes.secondary) ||
        !ReadAimGoal(context, inputs[5], chosen.upKind, givenUp)) {
        return;
    }

    const uint32 space =
        chosen.isUpInSpace ? FindPlacedElement(context, inputs[6]) : RigHierarchy::NoElement;
    if (chosen.isUpInSpace && space == RigHierarchy::NoElement) {
        return;
    }

    const Span<const RigConstraintParent> parents =
        ReadConstraintParents(context, child, inputs[1], inputs[2]);
    if (parents.IsEmpty()) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const auto aimIn = [&](const Quatd& rotation, RigPoseKind pose) noexcept {
        const RigAimGoal up =
            chosen.isUpInSpace
                ? givenUp.PlacedIn(hierarchy.Transform(space, RigSpace::Global, pose))
                : givenUp;
        return AimRotation(rotation, hierarchy.Transform(child, RigSpace::Global, pose).translation,
                           axes, MixedPlace(hierarchy, parents, pose), up);
    };
    // Initial에서 겨눈 회전과 자식의 차이다.
    Quatd offset = Quatd::Identity();
    if (chosen.keepsOffset) {
        const Quatd first =
            hierarchy.Transform(child, RigSpace::Global, RigPoseKind::Initial).rotation;
        offset = aimIn(first, RigPoseKind::Initial).Conjugate() * first;
    }

    // 간격을 뺀 회전에서 시작한다. 굴림을 정할 수 없는 프레임에도 앞 프레임의 간격이 쌓이지 않는다.
    const Quatd current = hierarchy.Transform(child, RigSpace::Global).rotation;
    const Quatd aimed = aimIn(current * offset.Conjugate(), RigPoseKind::Current);
    write.target =
        RemoveRigTransform(Transform3d(aimed * offset, Vec3d(), Vec3d(1.0, 1.0, 1.0)),
                           hierarchy.ParentTransform(child), hierarchy.PlacedLocal(child));
    write.rotation = RigFollowedAxes{chosen.followsX, chosen.followsY, chosen.followsZ};
    write.rotationOrder = chosen.rotationOrder;
    write.children = ReadChildMotion(inputs[weightPin + 1]);
    WriteConstrained(context, child, write);
}

constexpr StringView Category = "Constraints";

constexpr RigNodeType Nodes[] = {
    WithSettings<RigAimProperties, &ReadAim>(WithProperties(
        ExecutionNode("Rig.Aim", "Aim", Category, AimPins, &ExecuteAim,
                      "Look At Bone Point Eye Track",
                      "Turns the primary axis of an item toward a target, then rolls the secondary "
                      "axis toward Up. A target at the item itself, or an Up along the primary "
                      "axis, leaves that step out. To aim at a control, turn on Target In Space "
                      "and leave Target at 0."),
        &GeneratedType<RigAimProperties>::Schema, &DescribeAim<true>)),
    WithSettings<RigAimProperties, &ReadAim>(WithProperties(
        PureNode("Rig.AimTransform", "Aim Transform", Category, AimTransformPins,
                 &EvaluateAimTransform, "Look At Math Point",
                 "Returns Value turned so that its primary axis points at a target. Nothing is "
                 "changed."),
        &GeneratedType<RigAimProperties>::Schema, &DescribeAim<false>)),
    WithSettings<RigAimConstraintProperties, &ReadConstraint>(WithProperties(
        ExecutionNode("Rig.AimConstraint", "Aim Constraint", Category, ConstraintPins,
                      &ExecuteConstraint, "Look At Follow Point Maintain Offset",
                      "Turns Child toward the weighted center of Parents. With Keep Offset, Child "
                      "keeps the angle it has to the target in the initial pose, and a fixed Up "
                      "cancels out. To roll Child, move the item in Up Space or turn off Keep "
                      "Offset."),
        &GeneratedType<RigAimConstraintProperties>::Schema, &DescribeConstraint)),
};

} // namespace

Span<const RigNodeType> AimNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
