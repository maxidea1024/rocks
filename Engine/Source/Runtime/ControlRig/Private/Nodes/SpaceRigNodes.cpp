#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"
#include "RigTransformPart.h"

#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigSpaceValueProperties.generated.h>
#include <NodeGraph/NodePropertyReader.h>

// 다른 요소나 World를 기준으로 읽고 쓰는 노드다(Docs/Design/ControlRig 9.3절).
namespace rocks::rig_nodes {

namespace space_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin ChildPin = RigInputPin("Child", Type::Element);
constexpr RigNodePin ChildInitialPin =
    Labeled(RigInputPin("ChildInitial", Type::Bool), "Child Initial");
constexpr RigNodePin ParentPin = RigInputPin("Parent", Type::Element);
constexpr RigNodePin ParentInitialPin =
    Labeled(RigInputPin("ParentInitial", Type::Bool), "Parent Initial");
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");

constexpr RigNodePin GetPins[] = {ChildPin, ChildInitialPin, ParentPin, ParentInitialPin,
                                  RigOutputPin("Transform", Type::Transform)};
constexpr RigNodePin SetPins[] = {
    RigExecuteInputPin(),
    ChildPin,
    ParentPin,
    ParentInitialPin,
    RigInputPin("Value", Type::Transform),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetTranslationPins[] = {
    RigExecuteInputPin(),
    ChildPin,
    ParentPin,
    ParentInitialPin,
    RigInputPin("Value", Type::Vec3),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetRotationPins[] = {
    RigExecuteInputPin(),
    ChildPin,
    ParentPin,
    ParentInitialPin,
    RigInputPin("Value", Type::Quaternion),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin ProjectPins[] = {
    ChildPin,
    ChildInitialPin,
    Labeled(RigInputPin("OldParent", Type::Element), "Old Parent"),
    Labeled(RigInputPin("OldParentInitial", Type::Bool), "Old Parent Initial"),
    Labeled(RigInputPin("NewParent", Type::Element), "New Parent"),
    Labeled(RigInputPin("NewParentInitial", Type::Bool), "New Parent Initial"),
    RigOutputPin("Transform", Type::Transform),
};

// element와 isInitial 핀의 global이다. 거짓이면 오류를 알렸다.
bool ReadGlobal(RigNodeContext& context, const RigValueView& element, const RigValueView& isInitial,
                Transform3d& out) noexcept {
    const uint32 found = FindPlacedElement(context, element);
    if (found == RigHierarchy::NoElement) {
        return false;
    }

    out = ReadElement(context.Hierarchy(), found, RigSpace::Global, ReadPose(isInitial));
    return true;
}

void EvaluateGet(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    Transform3d child;
    Transform3d parent;
    if (ReadGlobal(context, inputs[0], inputs[1], child) &&
        ReadGlobal(context, inputs[2], inputs[3], parent)) {
        WriteTransform(context, RelativeTo(child, parent), outputs[0]);
    }
}

void EvaluateProject(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    Transform3d child;
    Transform3d oldParent;
    Transform3d newParent;
    if (ReadGlobal(context, inputs[0], inputs[1], child) &&
        ReadGlobal(context, inputs[2], inputs[3], oldParent) &&
        ReadGlobal(context, inputs[4], inputs[5], newParent)) {
        WriteTransform(context, PlacedIn(RelativeTo(child, oldParent), newParent), outputs[0]);
    }
}

// Child, Parent, Parent Initial, Value, Weight, Move Children의 순서다. Part는 Value가 정하는
// 성분이다. 나머지 성분은 지금 global이 그대로 남는다. 부모의 크기가 0이어도 자식이 눌리지 않는다.
template <typename Part>
void ExecuteSet(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    double weight = 0.0;
    if (!ReadWeight(context, inputs[4], weight)) {
        return;
    }

    const uint32 child = FindPlacedElement(context, inputs[0]);
    Transform3d parent;
    if (child == RigHierarchy::NoElement || !ReadGlobal(context, inputs[1], inputs[2], parent)) {
        return;
    }

    const RigElementWriter writer(context, RigSpace::Global, RigPoseKind::Current,
                                  ReadChildMotion(inputs[5]));
    Transform3d target = writer.Read(child);
    Transform3d relative = RelativeTo(target, parent);
    Part::Of(relative) = inputs[3].Get<typename Part::Value>();
    if (NormalizeTarget(context, child, relative)) {
        Transform3d placed = PlacedIn(relative, parent);
        Part::Of(target) = Part::Of(placed);
        writer.WriteBlended(child, target, weight);
    }
}

// To World Space와 To Rig Space의 설정이다.
struct SpaceSettings {
    RigSpaceValueType type = RigSpaceValueType::Position;
};

Result<RigSpaceValueType> ReadSpaceType(nodegraph::NodePropertyReader& properties) noexcept {
    auto type = properties.ReadInteger("type", static_cast<int64>(RigSpaceValueType::Position));
    if (!type) {
        return Result<RigSpaceValueType>::Failure(type.Error());
    }

    return type.Value() >= 0 && type.Value() < RigSpaceValueTypeCount
               ? Result<RigSpaceValueType>::Success(static_cast<RigSpaceValueType>(type.Value()))
               : Result<RigSpaceValueType>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ReadSpaceSettings(RigSettingsReader& reader, SpaceSettings& out) noexcept {
    auto type = ReadSpaceType(reader.Properties());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    out.type = type.Value();
    return Result<void>::Success();
}

Result<void> DescribeSpacePins(nodegraph::NodePropertyReader& properties,
                               RigNodePinList& pins) noexcept {
    auto type = ReadSpaceType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const Type valueType = RigPinValueTypeOf(type.Value());
    if (auto added = pins.Add(RigInputPin("Value", valueType)); !added) {
        return added;
    }

    return pins.Add(RigOutputPin("Result", valueType));
}

void EvaluateToWorld(RigNodeContext& context, const void* settings, Inputs inputs,
                     Outputs outputs) noexcept {
    const Transform3d& rig = context.RigToWorld();
    switch (static_cast<const SpaceSettings*>(settings)->type) {
    case RigSpaceValueType::Position:
        WriteVector(context, rig.TransformPoint(inputs[0].Get<Vec3d>()), outputs[0]);
        break;
    case RigSpaceValueType::Vector:
        WriteVector(context, rig.TransformVector(inputs[0].Get<Vec3d>()), outputs[0]);
        break;
    case RigSpaceValueType::Rotation:
        WriteRotation(context, rig.rotation * inputs[0].Get<Quatd>(), outputs[0]);
        break;
    case RigSpaceValueType::Transform:
        if (Transform3d value; ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
            WriteTransform(context, PlacedIn(value, rig), outputs[0]);
        }

        break;
    }
}

void EvaluateToRig(RigNodeContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    const Transform3d& rig = context.RigToWorld();
    switch (static_cast<const SpaceSettings*>(settings)->type) {
    case RigSpaceValueType::Position:
        WriteVector(context, InverseTransformPoint(rig, inputs[0].Get<Vec3d>()), outputs[0]);
        break;
    case RigSpaceValueType::Vector:
        WriteVector(context, InverseTransformVector(rig, inputs[0].Get<Vec3d>()), outputs[0]);
        break;
    case RigSpaceValueType::Rotation:
        WriteRotation(context, rig.rotation.Conjugate() * inputs[0].Get<Quatd>(), outputs[0]);
        break;
    case RigSpaceValueType::Transform:
        if (Transform3d value; ReadTransform(context, inputs[0].Get<Transform3d>(), value)) {
            WriteTransform(context, RelativeTo(value, rig), outputs[0]);
        }

        break;
    }
}

constexpr RigNodeType SpaceNode(StringView key, StringView displayName, RigEvaluateFn evaluate,
                                StringView keywords, StringView tooltip) noexcept {
    // rig를 쓰는 컴포넌트의 자리만 읽으므로 changesOverTime이 아니다. 그 자리가 바뀌면 부르는 쪽이
    // 다시 푼다.
    return WithSettings<SpaceSettings, &ReadSpaceSettings>(
        WithProperties(PureNode(key, displayName, "Hierarchy|Transform", Span<const RigNodePin>(),
                                evaluate, keywords, tooltip),
                       &GeneratedType<RigSpaceValueProperties>::Schema, &DescribeSpacePins));
}

constexpr StringView Category = "Hierarchy|Relative";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.GetRelativeTransform", "Get Relative Transform", Category, GetPins, &EvaluateGet,
             "Bone Control Local Space Offset",
             "Returns the transform of Child as seen from Parent. Parent does not have to be the "
             "real parent of Child."),
    PureNode("Rig.ProjectToNewParent", "Project To New Parent", Category, ProjectPins,
             &EvaluateProject, "Bone Control Space Switch Attach Transform",
             "Returns the global transform that Child would have if it moved with New Parent "
             "instead of Old Parent. Nothing is changed."),
    ExecutionNode("Rig.SetRelativeTransform", "Set Relative Transform", Category, SetPins,
                  &ExecuteSet<WholePart>, "Bone Control Local Space Offset Snap Attach",
                  "Moves Child to a transform that is relative to Parent. Child does not change "
                  "its parent."),
    ExecutionNode("Rig.SetRelativeTranslation", "Set Relative Translation", Category,
                  SetTranslationPins, &ExecuteSet<TranslationPart>,
                  "Bone Control Local Space Position Location Snap",
                  "Moves Child to a position that is relative to Parent and keeps its rotation and "
                  "scale."),
    ExecutionNode("Rig.SetRelativeRotation", "Set Relative Rotation", Category, SetRotationPins,
                  &ExecuteSet<RotationPart>, "Bone Control Local Space Orient Turn",
                  "Rotates Child relative to Parent and keeps its position and scale."),
    SpaceNode("Rig.ToWorldSpace", "To World Space", &EvaluateToWorld,
              "Component Global Location Convert",
              "Converts a value from the space of the rig to the space of the world."),
    SpaceNode("Rig.ToRigSpace", "To Rig Space", &EvaluateToRig,
              "From World Component Global Location Convert Actor",
              "Converts a value from the space of the world to the space of the rig. Use it for a "
              "place in the level, such as a door handle or an aim target."),
};

} // namespace

} // namespace space_rig_nodes_file

Span<const RigNodeType> SpaceNodes() noexcept {
    return space_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
