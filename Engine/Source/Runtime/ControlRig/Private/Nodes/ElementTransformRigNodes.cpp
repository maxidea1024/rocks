#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"
#include "RigTransformPart.h"

#include <ControlRig/RigSpace.generated.h>
#include <Core/Algorithms.h>

// 요소의 변환을 읽고 쓰는 노드다(Docs/Design/ControlRig 9.3절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr RigNodePin ItemPin = RigInputPin("Item", Type::Element);
constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));
constexpr RigNodePin SpacePin = RigEnumPin("Space", RigSpace::Global);
constexpr RigNodePin InitialPin = RigInputPin("Initial", Type::Bool);
constexpr RigNodePin WeightPin = RigInputPin("Weight", Type::Float, 1.0);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");

constexpr RigNodePin GetPins[] = {ItemPin, SpacePin, InitialPin,
                                  RigOutputPin("Transform", Type::Transform)};
constexpr RigNodePin GetAllPins[] = {ItemsPin, SpacePin, InitialPin,
                                     RigArrayPin(RigOutputPin("Transforms", Type::Transform))};
constexpr RigNodePin SetPins[] = {
    RigExecuteInputPin(),
    ItemPin,
    SpacePin,
    InitialPin,
    RigInputPin("Value", Type::Transform),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetTranslationPins[] = {
    RigExecuteInputPin(),
    ItemPin,
    SpacePin,
    InitialPin,
    RigInputPin("Value", Type::Vec3),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetRotationPins[] = {
    RigExecuteInputPin(),
    ItemPin,
    SpacePin,
    InitialPin,
    RigInputPin("Value", Type::Quaternion),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetScalePins[] = {
    RigExecuteInputPin(),
    ItemPin,
    SpacePin,
    InitialPin,
    RigInputPin("Value", Type::Vec3, Vec3d(1.0, 1.0, 1.0)),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetAllPins[] = {
    RigExecuteInputPin(),
    ItemsPin,
    SpacePin,
    InitialPin,
    RigArrayPin(RigInputPin("Values", Type::Transform)),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin OffsetPins[] = {
    RigExecuteInputPin(),
    ItemPin,
    RigInputPin("Offset", Type::Transform),
    WeightPin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};

void EvaluateGet(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const uint32 element = FindPlacedElement(context, inputs[0]);
    if (element != RigHierarchy::NoElement) {
        WriteTransform(
            context,
            ReadElement(context.Hierarchy(), element, ReadSpace(inputs[1]), ReadPose(inputs[2])),
            outputs[0]);
    }
}

void EvaluateGetAll(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const uint32 count = static_cast<uint32>(items.Size());
    if (!context.Spend(count) || !context.Resize(outputs[0], count)) {
        return;
    }

    const Span<Transform3d> results = outputs[0].Values<Transform3d>();
    const RigSpace space = ReadSpace(inputs[1]);
    const RigPoseKind pose = ReadPose(inputs[2]);
    for (uint32 index = 0; index < count; ++index) {
        // 읽지 못한 자리는 항등으로 남아 번호가 밀리지 않는다.
        const uint32 element = FindPlacedElement(context, items[index]);
        if (element != RigHierarchy::NoElement) {
            Transform3d value = ReadElement(context.Hierarchy(), element, space, pose);
            if (NormalizeTarget(context, element, value)) {
                results[index] = value;
            }
        }
    }
}

// Item, Space, Initial, Value, Weight, Move Children의 순서다. Part는 Value가 정하는
// 성분이다.
template <typename Part>
void ExecuteSet(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    double weight = 0.0;
    if (!ReadWeight(context, inputs[4], weight)) {
        return;
    }

    const uint32 element = FindPlacedElement(context, inputs[0]);
    if (element == RigHierarchy::NoElement) {
        return;
    }

    const RigElementWriter writer(context, ReadSpace(inputs[1]), ReadPose(inputs[2]),
                                  ReadChildMotion(inputs[5]));
    Transform3d target = writer.Read(element);
    Part::Of(target) = inputs[3].Get<typename Part::Value>();
    writer.WriteBlended(element, target, weight);
}

// 쓰기로 정한 요소 하나다.
struct TransformWrite {
    Transform3d target;
    uint32 element = 0;
    // 목록에서의 번호다.
    uint32 item = 0;
    uint32 rank = 0;
};

// 같은 요소가 여럿이면 목록의 뒤의 것만 남긴다. 남은 수를 돌려준다.
uint32 KeepLastWrites(Span<TransformWrite> writes) noexcept {
    algo::Sort(writes, [](const TransformWrite& left, const TransformWrite& right) noexcept {
        return left.element != right.element ? left.element < right.element
                                             : left.item < right.item;
    });
    uint32 count = 0;
    for (usize index = 0; index < writes.Size(); ++index) {
        if (index + 1 == writes.Size() || writes[index + 1].element != writes[index].element) {
            writes[count++] = writes[index];
        }
    }

    return count;
}

void ExecuteSetAll(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Span<const Transform3d> values = inputs[3].Values<Transform3d>();
    double weight = 0.0;
    if (!ReadWeight(context, inputs[4], weight)) {
        return;
    }

    if (items.Size() != values.Size()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const uint32 count = static_cast<uint32>(items.Size());
    if (count == 0 || !context.Spend(static_cast<uint64>(count) * 2)) {
        return;
    }

    const Span<TransformWrite> memory = context.Scratch<TransformWrite>(count);
    if (memory.Size() != count) {
        return;
    }

    // 쓰기 전에 목표를 모두 정한다. 하나씩 읽고 쓰면 부모를 따라 이미 움직인 자식을 다시 섞는다.
    const RigElementWriter writer(context, ReadSpace(inputs[1]), ReadPose(inputs[2]),
                                  ReadChildMotion(inputs[5]));
    uint32 used = 0;
    for (uint32 item = 0; item < count; ++item) {
        const uint32 element = FindPlacedElement(context, items[item]);
        Transform3d target = values[item];
        if (element == RigHierarchy::NoElement || !NormalizeTarget(context, element, target)) {
            continue;
        }

        target = weight < 1.0 ? BlendTransforms(writer.Read(element), target, weight) : target;
        memory[used++] = TransformWrite{target, element, item, 0};
    }

    const Span<TransformWrite> writes = memory.Left(KeepLastWrites(memory.Left(used)));
    for (const RigPoseKind pose : writer.Poses()) {
        for (TransformWrite& write : writes) {
            write.rank = context.Hierarchy().ParentRank(write.element, pose);
        }

        algo::Sort(writes, [](const TransformWrite& left, const TransformWrite& right) noexcept {
            return left.rank < right.rank;
        });
        for (const TransformWrite& write : writes) {
            writer.Write(write.element, write.target, pose);
        }
    }
}

void ExecuteOffset(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    double weight = 0.0;
    if (!ReadWeight(context, inputs[2], weight)) {
        return;
    }

    const uint32 element = FindPlacedElement(context, inputs[0]);
    Transform3d offset = inputs[1].Get<Transform3d>();
    if (element == RigHierarchy::NoElement || !NormalizeTarget(context, element, offset)) {
        return;
    }

    const RigElementWriter writer(context, RigSpace::Global, RigPoseKind::Current,
                                  ReadChildMotion(inputs[3]));
    writer.WriteBlended(element, PlacedIn(offset, writer.Read(element)), weight);
}

constexpr StringView Category = "Hierarchy|Transform";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.GetTransform", "Get Transform", Category, GetPins, &EvaluateGet,
             "Bone Control Null Pivot Location Position Rotation Scale",
             "Returns the transform of a bone, pivot, or control. The initial local transform of a "
             "control includes its offset. Use Get Control Value to read only the value."),
    PureNode("Rig.GetTransforms", "Get Transforms", Category, GetAllPins, &EvaluateGetAll,
             "Array Bones Controls Pose",
             "Returns the transform of each item. An item that does not exist returns the identity "
             "transform."),
    ExecutionNode("Rig.SetTransform", "Set Transform", Category, SetPins, &ExecuteSet<WholePart>,
                  "Bone Control Null Pivot Location Position Rotation Scale Move",
                  "Moves a bone, pivot, or control. Setting the initial transform of a control "
                  "moves its offset. During construction, set the initial transform. A change to "
                  "only the current transform does not remain after construction."),
    ExecutionNode("Rig.SetTranslation", "Set Translation", Category, SetTranslationPins,
                  &ExecuteSet<TranslationPart>, "Bone Control Location Position Move",
                  "Moves an item and keeps its rotation and scale."),
    ExecutionNode("Rig.SetRotation", "Set Rotation", Category, SetRotationPins,
                  &ExecuteSet<RotationPart>, "Bone Control Turn Orient",
                  "Rotates an item and keeps its translation and scale."),
    ExecutionNode("Rig.SetScale", "Set Scale", Category, SetScalePins, &ExecuteSet<ScalePart>,
                  "Bone Control Size", "Scales an item and keeps its translation and rotation."),
    ExecutionNode("Rig.SetTransforms", "Set Transforms", Category, SetAllPins, &ExecuteSetAll,
                  "Array Bones Controls Pose",
                  "Moves each item to the value at the same index. The order of the items does not "
                  "matter: the result is the same when a parent and its child are both in the "
                  "list. Does nothing when the arrays have different lengths."),
    ExecutionNode("Rig.OffsetTransform", "Offset Transform", Category, OffsetPins, &ExecuteOffset,
                  "Add Additive Move Rotate Bone Control",
                  "Moves an item by an offset in the space of the item."),
};

} // namespace

Span<const RigNodeType> ElementTransformNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
