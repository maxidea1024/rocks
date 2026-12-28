#include "BuiltInRigNodes.h"
#include "RigChain.h"
#include "RigElementAccess.h"
#include "RigGoalPins.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigTwoBoneIkProperties.generated.h>
#include <ControlRig/RigTwoBoneMathProperties.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/TwoBoneIk.h>

// 두 마디 팔다리의 노드다(Docs/Design/ControlRig 13.6절).
namespace rocks::rig_nodes {

namespace two_bone_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitY(0.0, 1.0, 0.0);

constexpr RigNodePin PolePin = RigInputPin("Pole", Type::Vec3);
constexpr RigNodePin PoleSpacePin = Labeled(RigInputPin("PoleSpace", Type::Element), "Pole Space");
constexpr RigNodePin AxisPins[] = {
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, UnitX), "Primary Axis"),
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3, UnitY), "Secondary Axis"),
    Labeled(RigInputPin("SecondaryAxisWeight", Type::Float, 1.0), "Secondary Axis Weight"),
};
constexpr RigNodePin LengthPins[] = {
    Labeled(RigInputPin("UpperLength", Type::Float), "Upper Length"),
    Labeled(RigInputPin("LowerLength", Type::Float), "Lower Length"),
};
constexpr RigNodePin StretchPins[] = {
    Labeled(RigInputPin("StretchStart", Type::Float, 0.75), "Stretch Start"),
    Labeled(RigInputPin("MaximumStretch", Type::Float, 1.25), "Maximum Stretch"),
};

constexpr RigNodePin LimbPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Upper", Type::Element),
    RigInputPin("Lower", Type::Element),
};
constexpr RigNodePin LimbLastPins[] = {
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};
constexpr RigNodePin PositionPins[] = {
    RigInputPin("Root", Type::Vec3),
    RigInputPin("Joint", Type::Vec3),
    RigInputPin("End", Type::Vec3),
    RigInputPin("Target", Type::Vec3),
};
constexpr RigNodePin PositionLastPins[] = {
    Labeled(RigOutputPin("SolvedJoint", Type::Vec3), "Solved Joint"),
    Labeled(RigOutputPin("SolvedEnd", Type::Vec3), "Solved End"),
};
constexpr RigNodePin TransformPins[] = {
    RigInputPin("Upper", Type::Transform),
    RigInputPin("Lower", Type::Transform),
    RigInputPin("End", Type::Transform),
    RigInputPin("Target", Type::Transform),
};
constexpr RigNodePin TransformLastPins[] = {
    Labeled(RigOutputPin("SolvedUpper", Type::Transform), "Solved Upper"),
    Labeled(RigOutputPin("SolvedLower", Type::Transform), "Solved Lower"),
    Labeled(RigOutputPin("SolvedEnd", Type::Transform), "Solved End"),
};
constexpr RigNodePin PolePositionPins[] = {
    RigInputPin("Upper", Type::Element),
    RigInputPin("Lower", Type::Element),
    RigInputPin("End", Type::Element),
    RigInputPin("Distance", Type::Float, 1.0),
    RigInputPin("Initial", Type::Bool),
    RigOutputPin("Position", Type::Vec3),
    Labeled(RigOutputPin("IsStraight", Type::Bool), "Is Straight"),
};

// 두 속성에 함께 있는 것이다.
template <typename T>
RigPropertyFields& ReadBend(RigPropertyFields& fields, T& out) noexcept {
    return fields.Enum("poleKind", RigPoleKind::Direction, out.poleKind)
        .Bool("isPoleInSpace", out.isPoleInSpace)
        .Bool("allowsStretch", out.allowsStretch);
}

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            RigTwoBoneIkProperties& out) noexcept {
    RigPropertyFields fields(properties);
    return ReadBend(fields.Bool("hasEnd", out.hasEnd), out).Finish();
}

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            RigTwoBoneMathProperties& out) noexcept {
    RigPropertyFields fields(properties);
    return ReadBend(fields, out).Finish();
}

template <typename T>
Result<void> ReadSettings(RigSettingsReader& reader, T& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

// Pole, 길이, 늘이기의 핀이다.
template <typename T>
Result<void> AddBendPins(RigNodePinList& pins, const T& chosen) noexcept {
    if (chosen.poleKind != RigPoleKind::Current) {
        if (auto added = AddGoalPins(pins, PolePin, PoleSpacePin, chosen.isPoleInSpace); !added) {
            return added;
        }
    }

    auto added = AddPins(pins, LengthPins);
    return added && chosen.allowsStretch ? AddPins(pins, StretchPins) : Move(added);
}

Result<void> DescribeLimb(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    RigTwoBoneIkProperties chosen;
    if (auto read = ReadProperties(properties, chosen); !read) {
        return read;
    }

    if (chosen.hasEnd) {
        if (auto added = pins.Add(RigInputPin("End", Type::Element)); !added) {
            return added;
        }
    }

    if (auto added = pins.Add(RigInputPin("Target", Type::Transform)); !added) {
        return added;
    }

    if (auto added = AddPins(pins, AxisPins); !added) {
        return added;
    }

    if (auto added = AddBendPins(pins, chosen); !added) {
        return added;
    }

    return AddPins(pins, LimbLastPins);
}

template <bool HasRotations>
Result<void> DescribeMath(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    RigTwoBoneMathProperties chosen;
    if (auto read = ReadProperties(properties, chosen); !read) {
        return read;
    }

    if (HasRotations) {
        if (auto added = AddPins(pins, AxisPins); !added) {
            return added;
        }
    }

    if (auto added = AddBendPins(pins, chosen); !added) {
        return added;
    }

    return HasRotations ? AddPins(pins, TransformLastPins) : AddPins(pins, PositionLastPins);
}

// AddBendPins가 더한 핀을 읽는다. input.root는 이미 있어야 한다. 0보다 크지 않은 길이는 0이다.
template <typename T>
bool ReadBendPins(RigNodeContext& context, const T& chosen, Inputs inputs, uint32& next,
                  TwoBoneIkInput& input) noexcept {
    if (chosen.poleKind != RigPoleKind::Current) {
        const RigTargetKind kind = chosen.poleKind == RigPoleKind::Position
                                       ? RigTargetKind::Position
                                       : RigTargetKind::Direction;
        RigAimGoal pole;
        if (!ReadGoalPins(context, inputs, next, kind, chosen.isPoleInSpace, pole)) {
            return false;
        }

        input.bend = pole.DirectionFrom(input.root);
    }

    if (!ReadFinite(context, inputs[next++], input.upperLength) ||
        !ReadFinite(context, inputs[next++], input.lowerLength)) {
        return false;
    }

    input.upperLength = input.upperLength > NearlyZeroNumber ? input.upperLength : 0.0;
    input.lowerLength = input.lowerLength > NearlyZeroNumber ? input.lowerLength : 0.0;
    input.allowsStretch = chosen.allowsStretch;
    return !chosen.allowsStretch || (ReadFinite(context, inputs[next++], input.stretchStart) &&
                                     ReadFinite(context, inputs[next++], input.maximumStretch));
}

// AxisPins를 읽는다.
bool ReadAxisPins(RigNodeContext& context, Inputs inputs, uint32& next, RigAimAxes& out) noexcept {
    // 가중이 0이면 굴리지 않는다. 할 일이 없는 것이 아니다.
    const bool hasAxes = ReadAimAxis(context, inputs[next], out.primary) &&
                         ReadAimAxis(context, inputs[next + 1], out.secondary) &&
                         ReadWeightOrZero(context, inputs[next + 2], out.secondaryWeight);
    next += 3;
    return hasAxes;
}

// rotation의 첫째 축을 segment 쪽으로, 둘째 축을 굽은 쪽으로 돌린다. 둘째 축은 굽는 면 안에서
// 마디와 함께 돈다. 굽은 쪽을 그대로 겨누면 마디가 90도를 넘게 접히는 순간 반 바퀴 뒤집힌다.
Quatd TurnToSegment(const Quatd& rotation, const Vec3d& segment, const TwoBoneIkResult& solved,
                    const RigAimAxes& axes) noexcept {
    const double length = segment.Length();
    const Vec3d along = length > NearlyZeroLength ? segment / length : solved.direction;
    const Vec3d side = Cross(Cross(solved.direction, solved.bend), along);
    return AimRotation(rotation, Vec3d(), axes, RigAimGoal{along, RigTargetKind::Direction},
                       RigAimGoal{side, RigTargetKind::Direction});
}

// 위와 아래의 자리와 회전을 푼 것으로 바꾼다. 거짓이면 길이가 없어 InvalidValue를 알렸다.
bool SolveLimbBones(RigNodeContext& context, const TwoBoneIkInput& input, const RigAimAxes& axes,
                    Transform3d& upper, Transform3d& lower, Vec3d& end) noexcept {
    TwoBoneIkResult solved;
    if (!SolveTwoBoneIk(input, solved)) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    upper.rotation = TurnToSegment(upper.rotation, solved.joint - input.root, solved, axes);
    lower.rotation = TurnToSegment(lower.rotation, solved.end - solved.joint, solved, axes);
    lower.translation = solved.joint;
    end = solved.end;
    return true;
}

void ExecuteLimb(RigExecutionContext& context, const void* settings, Inputs inputs,
                 Outputs) noexcept {
    const auto& chosen = *static_cast<const RigTwoBoneIkProperties*>(settings);
    double weight = 0.0;
    if (!ReadWeight(context, inputs[inputs.Size() - 2], weight)) {
        return;
    }

    uint32 next = 0;
    const usize count = chosen.hasEnd ? 3 : 2;
    RigElementRef items[3];
    for (usize index = 0; index < count; ++index) {
        items[index] = inputs[next++].Get<RigElementRef>();
    }

    uint32 elements[3] = {};
    Transform3d before[3];
    Transform3d after[3];
    Transform3d blended[3];
    RigChain chain{Span<uint32>(elements, count),
                   Span<Transform3d>(before, count),
                   Span<Transform3d>(after, count),
                   Span<Transform3d>(blended, count),
                   {}};
    Transform3d target = inputs[next++].Get<Transform3d>();
    RigAimAxes axes;
    if (!FindChain(context, Span<const RigElementRef>(items, count), chain.elements) ||
        !NormalizeTarget(context, items[count - 1].key, target) ||
        !ReadAxisPins(context, inputs, next, axes)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    chain.Load(hierarchy);
    TwoBoneIkInput input;
    input.root = before[0].translation;
    input.joint = before[1].translation;
    input.goal = target.translation;
    input.rootRotation = before[0].rotation;
    if (!ReadBendPins(context, chosen, inputs, next, input)) {
        return;
    }

    if (input.upperLength == 0.0) {
        input.upperLength = RestLength(hierarchy, elements[0], elements[1]);
    }

    if (chosen.hasEnd) {
        input.end = before[2].translation;
        if (input.lowerLength == 0.0) {
            input.lowerLength = RestLength(hierarchy, elements[1], elements[2]);
        }
    } else if (input.lowerLength == 0.0) {
        context.Fail(RigNodeError::InvalidValue, items[1].key);
        return;
    } else {
        input.end = input.joint + before[1].rotation.RotateVector(axes.primary) * input.lowerLength;
    }

    Vec3d end;
    if (!SolveLimbBones(context, input, axes, after[0], after[1], end)) {
        return;
    }

    if (chosen.hasEnd) {
        after[2] = Transform3d(target.rotation, end, target.scale);
    }

    chain.Write(context, weight, ReadChildMotion(inputs[inputs.Size() - 1]));
}

// 길이를 적지 않았으면 받은 자리 사이의 거리다.
void MeasureMissingLengths(TwoBoneIkInput& input) noexcept {
    input.upperLength =
        input.upperLength > 0.0 ? input.upperLength : Distance(input.root, input.joint);
    input.lowerLength =
        input.lowerLength > 0.0 ? input.lowerLength : Distance(input.joint, input.end);
}

bool SolvePositions(RigNodeContext& context, const RigTwoBoneMathProperties& chosen, Inputs inputs,
                    TwoBoneIkInput& input, TwoBoneIkResult& solved) noexcept {
    if (!input.root.IsFinite() || !input.joint.IsFinite() || !input.end.IsFinite() ||
        !input.goal.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    uint32 next = 4;
    if (!ReadBendPins(context, chosen, inputs, next, input)) {
        return false;
    }

    MeasureMissingLengths(input);
    if (!SolveTwoBoneIk(input, solved)) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    return true;
}

void EvaluatePositions(RigNodeContext& context, const void* settings, Inputs inputs,
                       Outputs outputs) noexcept {
    TwoBoneIkInput input;
    input.root = inputs[0].Get<Vec3d>();
    input.joint = inputs[1].Get<Vec3d>();
    input.end = inputs[2].Get<Vec3d>();
    input.goal = inputs[3].Get<Vec3d>();
    TwoBoneIkResult solved;
    if (!SolvePositions(context, *static_cast<const RigTwoBoneMathProperties*>(settings), inputs,
                        input, solved)) {
        solved.joint = input.joint;
        solved.end = input.end;
    }

    WriteVector(context, solved.joint, outputs[0]);
    WriteVector(context, solved.end, outputs[1]);
}

// 거짓이면 오류를 알렸고 out은 받은 것 그대로다.
bool SolveTransforms(RigNodeContext& context, const RigTwoBoneMathProperties& chosen, Inputs inputs,
                     Transform3d (&out)[3]) noexcept {
    Transform3d target = inputs[3].Get<Transform3d>();
    Transform3d upper = out[0];
    Transform3d lower = out[1];
    Transform3d end = out[2];
    for (Transform3d* const each : {&upper, &lower, &end, &target}) {
        if (!NormalizeTarget(context, RigElementKey(), *each)) {
            return false;
        }
    }

    RigAimAxes axes;
    TwoBoneIkInput input;
    input.root = upper.translation;
    input.joint = lower.translation;
    input.end = end.translation;
    input.goal = target.translation;
    input.rootRotation = upper.rotation;
    uint32 next = 4;
    if (!ReadAxisPins(context, inputs, next, axes) ||
        !ReadBendPins(context, chosen, inputs, next, input)) {
        return false;
    }

    MeasureMissingLengths(input);
    Vec3d place;
    if (!SolveLimbBones(context, input, axes, upper, lower, place)) {
        return false;
    }

    out[0] = upper;
    out[1] = lower;
    out[2] = Transform3d(target.rotation, place, target.scale);
    return true;
}

void EvaluateTransforms(RigNodeContext& context, const void* settings, Inputs inputs,
                        Outputs outputs) noexcept {
    Transform3d bones[3] = {inputs[0].Get<Transform3d>(), inputs[1].Get<Transform3d>(),
                            inputs[2].Get<Transform3d>()};
    (void)SolveTransforms(context, *static_cast<const RigTwoBoneMathProperties*>(settings), inputs,
                          bones);
    for (usize index = 0; index < 3; ++index) {
        WriteTransform(context, bones[index], outputs[index]);
    }
}

// 요소 셋의 자리로 굽은 쪽을 구한다. wanted는 다 펴져 있을 때의 쪽이다. 거짓이면 길이가 없다.
bool FindBend(const RigHierarchy& hierarchy, const uint32 (&elements)[3], RigPoseKind pose,
              const Vec3d& wanted, TwoBoneIkInput& input, TwoBoneIkResult& solved) noexcept {
    const Transform3d upper = hierarchy.Transform(elements[0], RigSpace::Global, pose);
    input = {};
    input.root = upper.translation;
    input.rootRotation = upper.rotation;
    input.joint = hierarchy.Transform(elements[1], RigSpace::Global, pose).translation;
    input.end = hierarchy.Transform(elements[2], RigSpace::Global, pose).translation;
    input.goal = input.end;
    MeasureMissingLengths(input);
    if (!SolveTwoBoneIk(input, solved)) {
        return false;
    }

    if (solved.isStraight && wanted != Vec3d::Zero()) {
        input.bend = wanted;
        (void)SolveTwoBoneIk(input, solved);
    }

    return true;
}

void EvaluatePolePosition(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    const RigElementRef items[3] = {inputs[0].Get<RigElementRef>(), inputs[1].Get<RigElementRef>(),
                                    inputs[2].Get<RigElementRef>()};
    uint32 elements[3] = {};
    double distance = 0.0;
    if (!FindChain(context, items, elements) || !ReadFinite(context, inputs[3], distance)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const RigPoseKind pose = ReadPose(inputs[4]);
    TwoBoneIkInput input;
    TwoBoneIkResult solved;
    // 다 펴져 있으면 처음 자세에서 굽은 쪽을 위 요소의 회전으로 옮겨 쓴다.
    Vec3d first;
    if (pose == RigPoseKind::Current &&
        FindBend(hierarchy, elements, RigPoseKind::Initial, Vec3d(), input, solved) &&
        !solved.isStraight) {
        first =
            hierarchy.Transform(elements[0], RigSpace::Global)
                .rotation.RotateVector(input.rootRotation.Conjugate().RotateVector(solved.bend));
    }

    if (!FindBend(hierarchy, elements, pose, first, input, solved)) {
        // 셋이 한 점에 있다. 굽은 쪽도 팔의 길이도 없다.
        WriteVector(context, input.joint, outputs[0]);
        outputs[1].Get<bool>() = true;
        return;
    }

    const double reach = (input.upperLength + input.lowerLength) * math::Max(distance, 0.0);
    WriteVector(context, input.joint + solved.bend * reach, outputs[0]);
    outputs[1].Get<bool>() = solved.isStraight;
}

constexpr StringView Category = "Solvers";

constexpr RigNodeType Nodes[] = {
    WithSettings<RigTwoBoneIkProperties, &ReadSettings<RigTwoBoneIkProperties>>(WithProperties(
        ExecutionNode("Rig.TwoBoneIK", "Two Bone IK", Category, LimbPins, &ExecuteLimb,
                      "Basic IK Arm Leg Limb Pole Vector",
                      "Moves an arm or a leg so that End reaches Target. The primary axis of a "
                      "bone points at the next bone and the secondary axis points at the bend. "
                      "With the pole at Current, the limb keeps bending the way it bends now. A "
                      "length of 0 is measured in the initial pose."),
        &GeneratedType<RigTwoBoneIkProperties>::Schema, &DescribeLimb)),
    WithSettings<RigTwoBoneMathProperties, &ReadSettings<RigTwoBoneMathProperties>>(WithProperties(
        PureNode("Rig.TwoBoneIKPositions", "Two Bone IK Positions", Category, PositionPins,
                 &EvaluatePositions, "Math Vectors Arm Leg Limb Pole Vector",
                 "Returns where the joint and the end of a limb go when the end reaches for "
                 "Target. Nothing is changed. A length of 0 is measured between the given "
                 "positions."),
        &GeneratedType<RigTwoBoneMathProperties>::Schema, &DescribeMath<false>)),
    WithSettings<RigTwoBoneMathProperties, &ReadSettings<RigTwoBoneMathProperties>>(WithProperties(
        PureNode("Rig.TwoBoneIKTransforms", "Two Bone IK Transforms", Category, TransformPins,
                 &EvaluateTransforms, "Math Arm Leg Limb Pole Vector",
                 "Returns the transforms of a limb whose end reaches for Target. Nothing is "
                 "changed. A length of 0 is measured between the given transforms."),
        &GeneratedType<RigTwoBoneMathProperties>::Schema, &DescribeMath<true>)),
    PureNode("Rig.PolePosition", "Pole Position", Category, PolePositionPins, &EvaluatePolePosition,
             "Knee Elbow Bend Vector IK FK Match",
             "Returns a point beside the middle joint of a limb, on the side it bends to. Distance "
             "is a multiple of the length of the limb. Used as the pole of Two Bone IK, it keeps "
             "the joint where it is. For a straight limb the side comes from the initial pose."),
};

} // namespace

} // namespace two_bone_rig_nodes_file

Span<const RigNodeType> TwoBoneNodes() noexcept {
    return two_bone_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
