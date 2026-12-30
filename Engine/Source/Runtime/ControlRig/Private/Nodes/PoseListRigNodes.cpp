#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigElementAccess.h"
#include "RigElementList.h"
#include "RigNodeTable.h"

#include <ControlRig/RigElementFilter.generated.h>
#include <ControlRig/RigPoseItem.h>
#include <Core/Math/MathUtility.h>

// pose를 배열들로 묶고 나누는 노드다(Docs/Design/ControlRig 9.10절).
namespace rocks::rig_nodes {

namespace pose_list_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin MakePins[] = {
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigArrayPin(RigInputPin("Local", Type::Transform)),
    RigArrayPin(RigInputPin("Global", Type::Transform)),
    Labeled(RigArrayPin(RigInputPin("CurveValues", Type::Float)), "Curve Values"),
    RigArrayPin(RigOutputPin("Pose", Type::PoseItem)),
};
constexpr RigNodePin BreakPins[] = {
    RigArrayPin(RigInputPin("Pose", Type::PoseItem)),
    RigEnumPin("Kind", RigElementFilter::All),
    RigArrayPin(RigOutputPin("Items", Type::Element)),
    RigArrayPin(RigOutputPin("Local", Type::Transform)),
    RigArrayPin(RigOutputPin("Global", Type::Transform)),
    Labeled(RigArrayPin(RigOutputPin("CurveValues", Type::Float)), "Curve Values"),
};

// Items, Local, Global, Curve Values의 순서다. 쓸 수 없는 값인 항목은 알리고 뺀다.
void EvaluateMake(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Span<const Transform3d> local = inputs[1].Values<Transform3d>();
    const Span<const Transform3d> global = inputs[2].Values<Transform3d>();
    const Span<const double> curves = inputs[3].Values<double>();
    if (!SpendItems(context, Type::PoseItem, items.Size()) ||
        !context.Resize(outputs[0], static_cast<uint32>(items.Size()))) {
        return;
    }

    uint32 count = 0;
    for (usize index = 0; index < items.Size(); ++index) {
        RigPoseItem item;
        item.element = context.Resolve(items[index]);
        const RigElementKey& key = item.element.key;
        if (HasRigTransform(key.kind)) {
            item.local = index < local.Size() ? local[index] : Transform3d::Identity();
            item.global = index < global.Size() ? global[index] : Transform3d::Identity();
            if (!NormalizeTarget(context, key, item.local) ||
                !NormalizeTarget(context, key, item.global)) {
                continue;
            }
        } else if (index < curves.Size()) {
            item.curveValue = curves[index];
            item.hasCurveValue = true;
            if (!math::IsFinite(item.curveValue)) {
                context.Fail(RigNodeError::NotFinite, key);
                continue;
            }
        }

        outputs[0].Values<RigPoseItem>()[count++] = item;
    }

    (void)context.Resize(outputs[0], count);
}

void EvaluateBreak(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Span<const RigPoseItem> pose = inputs[0].Values<RigPoseItem>();
    const RigElementFilter filter = ReadFilter(inputs[1]);
    if (!SpendItems(context, Type::PoseItem, pose.Size())) {
        return;
    }

    uint32 count = 0;
    for (const RigPoseItem& item : pose) {
        count += PassesFilter(item.element.key.kind, filter) ? 1 : 0;
    }

    for (const RigValueSlot& output : outputs) {
        if (!context.Resize(output, count)) {
            return;
        }
    }

    uint32 next = 0;
    for (const RigPoseItem& item : pose) {
        if (PassesFilter(item.element.key.kind, filter)) {
            outputs[0].Values<RigElementRef>()[next] = item.element;
            outputs[1].Values<Transform3d>()[next] = item.local;
            outputs[2].Values<Transform3d>()[next] = item.global;
            outputs[3].Values<double>()[next] = item.curveValue;
            ++next;
        }
    }
}

constexpr StringView Category = "Hierarchy|Pose";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.MakePose", "Make Pose", Category, MakePins, &EvaluateMake,
             "Join Create Array Transform Curve Cache",
             "Makes a pose from arrays that have one entry for each item. A transform that a "
             "shorter array does not have is the identity, and a curve without a value has none."),
    PureNode("Rig.BreakPose", "Break Pose", Category, BreakPins, &EvaluateBreak,
             "Split Get Items Array Transform Curve Cache",
             "Returns the items of a pose and their values as arrays of the same length. Items of "
             "another kind are left out."),
};

} // namespace

} // namespace pose_list_rig_nodes_file

Span<const RigNodeType> PoseListNodes() noexcept {
    return pose_list_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
