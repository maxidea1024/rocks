#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"

#include <ControlRig/RigExecutionContext.h>

// 커브의 값을 읽고 쓰는 노드다(Docs/Design/ControlRig 9.6절).
namespace rocks::rig_nodes {

namespace curve_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin CurvePin =
    RigInputPin("Curve", Type::Element, {RigElementKind::Curve, StringView()});

constexpr RigNodePin GetPins[] = {CurvePin, RigOutputPin("Value", Type::Float),
                                  Labeled(RigOutputPin("HasValue", Type::Bool), "Has Value")};
constexpr RigNodePin SetPins[] = {RigExecuteInputPin(), CurvePin, RigInputPin("Value", Type::Float),
                                  RigExecuteOutputPin()};
constexpr RigNodePin UnsetPins[] = {RigExecuteInputPin(), CurvePin, RigExecuteOutputPin()};

void EvaluateGet(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const uint32 curve = context.FindElement(inputs[0], RigElementKind::Curve);
    if (curve != RigHierarchy::NoElement) {
        outputs[0].Get<double>() = context.Hierarchy().CurveValue(curve);
        outputs[1].Get<bool>() = context.Hierarchy().HasCurveValue(curve);
    }
}

void ExecuteSet(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const uint32 curve = context.FindElement(inputs[0], RigElementKind::Curve);
    if (curve != RigHierarchy::NoElement &&
        !context.Hierarchy().SetCurveValue(curve, inputs[1].Get<double>())) {
        context.Fail(RigNodeError::NotFinite, context.Hierarchy().Key(curve));
    }
}

void ExecuteUnset(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const uint32 curve = context.FindElement(inputs[0], RigElementKind::Curve);
    if (curve != RigHierarchy::NoElement) {
        context.Hierarchy().ClearCurveValue(curve);
    }
}

constexpr StringView Category = "Hierarchy|Curve";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.GetCurveValue", "Get Curve Value", Category, GetPins, &EvaluateGet,
             "Morph Target Animation Float",
             "Returns the value of an animation curve. Has Value is false when the animation does "
             "not have the curve and the rig has not set it."),
    ExecutionNode("Rig.SetCurveValue", "Set Curve Value", Category, SetPins, &ExecuteSet,
                  "Morph Target Animation Float", "Sets the value of an animation curve."),
    ExecutionNode("Rig.UnsetCurveValue", "Unset Curve Value", Category, UnsetPins, &ExecuteUnset,
                  "Morph Target Animation Clear Remove",
                  "Removes the value of an animation curve, so that the rig does not output it."),
};

} // namespace

} // namespace curve_rig_nodes_file

Span<const RigNodeType> CurveNodes() noexcept {
    return curve_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
