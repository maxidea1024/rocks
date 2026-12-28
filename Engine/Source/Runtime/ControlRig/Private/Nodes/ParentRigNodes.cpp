#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigParentTargetProperties.generated.h>
#include <ControlRig/RigParentWeightProperties.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <NodeGraph/NodePropertyReader.h>

// 따르는 부모를 읽고 바꾸는 노드다(Docs/Design/ControlRig 9.5절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr RigNodePin ChildPin =
    RigInputPin("Child", Type::Element, {RigElementKind::Control, StringView()});
constexpr RigNodePin ParentsPin = RigArrayPin(RigInputPin("Parents", Type::Element));

constexpr RigNodePin KeepGlobalPin(bool isKept) noexcept {
    return Labeled(RigInputPin("KeepGlobal", Type::Bool, isKept), "Keep Global");
}

constexpr RigNodePin ChangePins[] = {RigExecuteInputPin(), ChildPin};
constexpr RigNodePin GetWeightPins[] = {ChildPin, RigInputPin("Initial", Type::Bool),
                                        RigArrayPin(RigOutputPin("Parents", Type::Element)),
                                        RigArrayPin(RigOutputPin("Weights", Type::Vec3))};

struct SwitchSettings {
    RigParentTarget target = RigParentTarget::Parent;
};

Result<RigParentTarget> ReadTarget(nodegraph::NodePropertyReader& properties) noexcept {
    auto target = properties.ReadInteger("target", static_cast<int64>(RigParentTarget::Parent));
    if (!target) {
        return Result<RigParentTarget>::Failure(target.Error());
    }

    const bool isKnown =
        target.Value() >= 0 && target.Value() <= static_cast<int64>(RigParentTarget::Origin);
    return isKnown ? Result<RigParentTarget>::Success(static_cast<RigParentTarget>(target.Value()))
                   : Result<RigParentTarget>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ReadSwitchSettings(RigSettingsReader& reader, SwitchSettings& out) noexcept {
    auto target = ReadTarget(reader.Properties());
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    out.target = target.Value();
    return Result<void>::Success();
}

Result<void> DescribeSwitchPins(nodegraph::NodePropertyReader& properties,
                                RigNodePinList& pins) noexcept {
    auto target = ReadTarget(properties);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value() == RigParentTarget::Parent) {
        if (auto added = pins.Add(RigInputPin("Parent", Type::Element)); !added) {
            return added;
        }
    }

    if (auto added = pins.Add(KeepGlobalPin(true)); !added) {
        return added;
    }

    return pins.Add(RigExecuteOutputPin());
}

Result<void> DescribeWeightPins(nodegraph::NodePropertyReader& properties,
                                RigNodePinList& pins) noexcept {
    auto isPerComponent = properties.ReadBool("isPerComponent", false);
    if (!isPerComponent) {
        return Result<void>::Failure(isPerComponent.Error());
    }

    const RigNodePin added[] = {
        ParentsPin,
        RigArrayPin(RigInputPin("Weights", isPerComponent.Value() ? Type::Vec3 : Type::Float)),
        KeepGlobalPin(false),
        RigExecuteOutputPin(),
    };
    for (const RigNodePin& pin : added) {
        if (auto result = pins.Add(pin); !result) {
            return result;
        }
    }

    return Result<void>::Success();
}

// 부모를 바꿀 수 있는 요소의 번호다. 아니면 WrongElementKind를 알리고 NoElement다.
uint32 FindChild(RigNodeContext& context, const RigValueView& child) noexcept {
    const uint32 found = context.FindElement(child);
    if (found == RigHierarchy::NoElement || context.Hierarchy().AllowsParentChange(found)) {
        return found;
    }

    context.Fail(RigNodeError::WrongElementKind, context.Hierarchy().Key(found));
    return RigHierarchy::NoElement;
}

// 다른 요소가 따를 수 있는 요소의 번호다.
uint32 RequireParent(RigNodeContext& context, uint32 parent) noexcept {
    if (parent == RigHierarchy::NoElement || context.Hierarchy().AllowsChildren(parent)) {
        return parent;
    }

    context.Fail(RigNodeError::WrongElementKind, context.Hierarchy().Key(parent));
    return RigHierarchy::NoElement;
}

RigParentChange ReadChange(const RigValueView& isKept) noexcept {
    return isKept.Get<bool>() ? RigParentChange::KeepGlobal : RigParentChange::KeepLocal;
}

// 종류와 수는 먼저 확인했으므로 InvalidArgument는 나오지 않는다.
void ReportChange(RigNodeContext& context, uint32 child, const Result<void>& changed) noexcept {
    if (changed) {
        return;
    }

    RigNodeError error = RigNodeError::OutOfMemory;
    if (changed.Error() == ErrorCode::CycleDetected) {
        error = RigNodeError::ParentCycle;
    } else if (changed.Error() == ErrorCode::CapacityExceeded) {
        error = RigNodeError::LimitExceeded;
    }

    context.Fail(error, context.Hierarchy().Key(child));
}

// 부모를 바꾸는 자세들이다. 만들기가 끝나면 Current가 Initial로 돌아가므로 둘 다 바꾼다.
Span<const RigPoseKind> ChangedPoses(const RigNodeContext& context) noexcept {
    static constexpr RigPoseKind Poses[] = {RigPoseKind::Current, RigPoseKind::Initial};
    return Span<const RigPoseKind>(Poses, context.Event() == RigEvent::Construction ? 2 : 1);
}

// Initial에서 따르던 부모들로 돌아간다.
void RestoreParents(RigExecutionContext& context, uint32 child, RigParentChange change) noexcept {
    RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 count = hierarchy.ParentCount(child);
    const Span<RigParentWeight> weights = context.Scratch<RigParentWeight>(count);
    if (count == 0 || weights.Size() != count) {
        return;
    }

    for (uint32 index = 0; index < count; ++index) {
        weights[index] = hierarchy.ParentWeight(child, index, RigPoseKind::Initial);
    }

    ReportChange(context, child, hierarchy.SetParentWeights(child, weights, change));
}

void ExecuteSwitch(RigExecutionContext& context, const void* settings, Inputs inputs,
                   Outputs) noexcept {
    const uint32 child = FindChild(context, inputs[0]);
    if (child == RigHierarchy::NoElement) {
        return;
    }

    const RigParentTarget target = static_cast<const SwitchSettings*>(settings)->target;
    const RigParentChange change = ReadChange(inputs[inputs.Size() - 1]);
    if (target == RigParentTarget::Default) {
        RestoreParents(context, child, change);
        return;
    }

    uint32 parent = RigHierarchy::NoElement;
    if (target == RigParentTarget::Parent) {
        parent = RequireParent(context, context.FindElement(inputs[1]));
        if (parent == RigHierarchy::NoElement) {
            return;
        }
    }

    for (const RigPoseKind pose : ChangedPoses(context)) {
        ReportChange(context, child, context.Hierarchy().SwitchParent(child, parent, change, pose));
    }
}

void EvaluateGetWeights(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    const uint32 child = FindChild(context, inputs[0]);
    if (child == RigHierarchy::NoElement) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 count = hierarchy.ParentCount(child);
    if (!context.Spend(count) || !context.Resize(outputs[0], count) ||
        !context.Resize(outputs[1], count)) {
        return;
    }

    const Span<RigElementRef> parents = outputs[0].Values<RigElementRef>();
    const Span<Vec3d> weights = outputs[1].Values<Vec3d>();
    for (uint32 index = 0; index < count; ++index) {
        const uint32 parent = hierarchy.Parent(child, index);
        parents[index] = RigElementRef{hierarchy.Key(parent), parent};
        const RigParentWeight weight = hierarchy.ParentWeight(child, index, ReadPose(inputs[1]));
        weights[index] = Vec3d(weight.translation, weight.rotation, weight.scale);
    }
}

RigParentWeight ReadParentWeight(const RigValueView& weights, uint32 index) noexcept {
    if (weights.Type() == Type::Float) {
        return RigParentWeight(weights.Values<double>()[index]);
    }

    const Vec3d& weight = weights.Values<Vec3d>()[index];
    return RigParentWeight(weight.x, weight.y, weight.z);
}

// Child, Parents, Weights, Keep Global의 순서다.
void ExecuteSetWeights(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const uint32 child = FindChild(context, inputs[0]);
    if (child == RigHierarchy::NoElement) {
        return;
    }

    const Span<const RigElementRef> items = inputs[1].Values<RigElementRef>();
    if (items.Size() != inputs[2].AsArray().Count()) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    if (items.Size() > RigHierarchy::MaxParents) {
        context.Fail(RigNodeError::LimitExceeded, context.Hierarchy().Key(child));
        return;
    }

    const uint32 count = static_cast<uint32>(items.Size());
    if (!context.Spend(count)) {
        return;
    }

    uint32 parents[RigHierarchy::MaxParents];
    RigParentWeight weights[RigHierarchy::MaxParents];
    uint32 used = 0;
    for (uint32 index = 0; index < count; ++index) {
        const uint32 parent = RequireParent(context, context.FindElement(items[index]));
        if (parent == RigHierarchy::NoElement) {
            continue;
        }

        const RigParentWeight weight = ReadParentWeight(inputs[2], index);
        if (!weight.IsFinite()) {
            context.Fail(RigNodeError::NotFinite, items[index].key);
            continue;
        }

        parents[used] = parent;
        weights[used] = weight;
        ++used;
    }

    // 적은 부모를 하나도 쓸 수 없으면 원점으로 떨어뜨리지 않고 앞 부모를 둔다.
    if (count != 0 && used == 0) {
        return;
    }

    for (const RigPoseKind pose : ChangedPoses(context)) {
        ReportChange(context, child,
                     context.Hierarchy().SetParents(child, Span<const uint32>(parents, used),
                                                    Span<const RigParentWeight>(weights, used),
                                                    ReadChange(inputs[3]), pose));
    }
}

constexpr StringView Category = "Hierarchy|Parent";

constexpr RigNodeType Nodes[] = {
    WithSettings<SwitchSettings, &ReadSwitchSettings>(WithProperties(
        ExecutionNode("Rig.SwitchParent", "Switch Parent", Category, ChangePins, &ExecuteSwitch,
                      "Space Switch Attach Detach World Reparent",
                      "Makes a pivot or control follow one parent. A parent that is not in the "
                      "list of parents is added. Default returns to the parents of the initial "
                      "pose. Origin follows the origin of the rig. It is safe to run this node "
                      "every frame."),
        &GeneratedType<RigParentTargetProperties>::Schema, &DescribeSwitchPins)),
    PureNode("Rig.GetParentWeights", "Get Parent Weights", Category, GetWeightPins,
             &EvaluateGetWeights, "Space Array Influence",
             "Returns every parent in the list of a pivot or control and its weights for "
             "translation, rotation, and scale. Parents with a weight of 0 are included."),
    WithProperties(
        ExecutionNode("Rig.SetParentWeights", "Set Parent Weights", Category, ChangePins,
                      &ExecuteSetWeights, "Space Switch Blend Influence Constraint",
                      "Makes a pivot or control follow a blend of parents. The weight of a parent "
                      "that is not in Parents becomes 0. When Keep Global is off, the item moves "
                      "as the weights change, which is what a blend slider needs."),
        &GeneratedType<RigParentWeightProperties>::Schema, &DescribeWeightPins),
};

} // namespace

Span<const RigNodeType> ParentNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
