#include "BuiltInRigNodes.h"
#include "RigCurveSettings.h"
#include "RigEase.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <ControlRig/RigCurveProperties.generated.h>
#include <ControlRig/RigCurveProperties.h>
#include <ControlRig/RigEaseType.generated.h>
#include <ControlRig/RigEaseType.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Math/MathUtility.h>

// 시간과, 시간에 따라 변하는 값의 모양을 정하는 노드다(Docs/Design/ControlRig 10.8절).
namespace rocks::rig_nodes {

namespace time_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin SecondsPins[] = {RigOutputPin("Seconds", Type::Float)};
constexpr RigNodePin EasePins[] = {RigInputPin("Value", Type::Float),
                                   RigEnumPin("Type", RigEaseType::CubicInOut),
                                   RigOutputPin("Result", Type::Float)};
constexpr RigNodePin CurvePins[] = {RigInputPin("Value", Type::Float),
                                    RigOutputPin("Result", Type::Float)};

void EvaluateDeltaSeconds(RigNodeContext& context, const void*, Inputs, Outputs outputs) noexcept {
    outputs[0].Get<double>() = context.DeltaSeconds();
}

void EvaluateWorldSeconds(RigNodeContext& context, const void*, Inputs, Outputs outputs) noexcept {
    outputs[0].Get<double>() = context.WorldSeconds();
}

void EvaluateEase(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const double value = inputs[0].Get<double>();
    RigEaseType type = RigEaseType::Linear;
    if (math::IsNaN(value)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (ReadEase(context, inputs[1], type)) {
        outputs[0].Get<double>() = EaseRatio(type, value);
    }
}

Result<void> ReadCurve(RigSettingsReader& reader, RigCurveSettings& out) noexcept {
    return ReadRigCurve(reader, "curve", out);
}

void EvaluateCurve(RigNodeContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    const double value = inputs[0].Get<double>();
    if (!math::IsFinite(value)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    WriteNumber(context, static_cast<const RigCurveSettings*>(settings)->Evaluate(value), false,
                outputs[0]);
}

constexpr StringView Category = "Time";

constexpr RigNodeType Nodes[] = {
    ChangingOverTime(PureNode("Rig.DeltaSeconds", "Delta Seconds", Category, SecondsPins,
                              &EvaluateDeltaSeconds, "Get Delta Time Elapsed Frame Tick",
                              "Returns the time since the last update of the rig, in seconds.")),
    ChangingOverTime(
        PureNode("Rig.WorldSeconds", "World Seconds", Category, SecondsPins, &EvaluateWorldSeconds,
                 "Get World Time Absolute Clock Now",
                 "Returns the time of the world in seconds. It stops when the game is paused.")),
    PureNode("Rig.Math.Ease", "Ease", "Math|Interpolation", EasePins, &EvaluateEase,
             "Easing Curve Smooth Bounce Elastic Interpolate",
             "Changes how a value moves from 0 to 1, for example slowly at the start and the end. "
             "Values outside 0 to 1 are clamped."),
    WithSettings<RigCurveSettings, &ReadCurve>(WithProperties(
        PureNode("Rig.EvaluateCurve", "Evaluate Curve", "Math|Interpolation", CurvePins,
                 &EvaluateCurve, "Float Rich Curve Remap Graph Easing",
                 "Returns the height of the curve at Value. The curve is stored in the node. "
                 "Outside the keys it keeps the first or last height unless the curve says "
                 "otherwise. Use Remap to change the range of the input or the output."),
        &GeneratedType<RigCurveProperties>::Schema, nullptr)),
};

} // namespace

} // namespace time_rig_nodes_file

Span<const RigNodeType> TimeNodes() noexcept {
    return time_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
