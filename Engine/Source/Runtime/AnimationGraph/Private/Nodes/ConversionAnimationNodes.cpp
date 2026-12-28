#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.h>
#include <Base/NumericLimits.h>
#include <Meta/GeneratedType.h>
#include <Platform/PlatformMath.h>

// 정수로 바꾸기, 저절로 들어가는 변환, 커브 노드다(Docs/Design/AnimationGraph 13.4절).
namespace rocks::animation_nodes {

namespace {

using ConversionPin = AnimationPinType;

template <ConversionPin From, ConversionPin To>
constexpr AnimationNodePin ConvertPins[] = {
    AnimationInputPin("Value", From),
    AnimationOutputPin("Result", To),
};

// int32 밖의 값은 가까운 끝값이다. value는 정수로 맞춘 값이고 유한하다.
int32 SaturateInt(double value) noexcept {
    constexpr double Lowest = NumericLimits<int32>::Min();
    constexpr double Highest = NumericLimits<int32>::Max();
    if (value <= Lowest) {
        return NumericLimits<int32>::Min();
    }

    return value >= Highest ? NumericLimits<int32>::Max() : static_cast<int32>(value);
}

void Truncate(AnimationValueContext&, const void*, ValueInputs inputs,
              ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromInt(SaturateInt(inputs[0].AsFloat()));
}

void Floor(AnimationValueContext&, const void*, ValueInputs inputs, ValueOutputs outputs) noexcept {
    const double value = inputs[0].AsFloat();
    outputs[0] = AnimationValueSlot::FromInt(SaturateInt(platform::PlatformMath::Floor(value)));
}

// 0.5는 큰 쪽으로 간다(UE FMath::RoundToInt). double로 더해야 0.5 바로 아래의 값이 올라가지 않는다.
void Round(AnimationValueContext&, const void*, ValueInputs inputs, ValueOutputs outputs) noexcept {
    const double value = inputs[0].AsFloat();
    outputs[0] =
        AnimationValueSlot::FromInt(SaturateInt(platform::PlatformMath::Floor(value + 0.5)));
}

void BoolToInt(AnimationValueContext&, const void*, ValueInputs inputs,
               ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromInt(inputs[0].AsBool() ? 1 : 0);
}

void BoolToFloat(AnimationValueContext&, const void*, ValueInputs inputs,
                 ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(inputs[0].AsBool() ? 1.0f : 0.0f);
}

void IntToFloat(AnimationValueContext&, const void*, ValueInputs inputs,
                ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(static_cast<float>(inputs[0].AsInt()));
}

struct CurveSettings {
    uint32 curve = 0;
};

Result<void> ReadCurve(AnimationSettingsReader& reader, CurveSettings& out) noexcept {
    auto curve = reader.ReadReference("curve", AnimationReferenceKind::Curve);
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    out.curve = curve.Value();
    return Result<void>::Success();
}

Result<void> CollectCurve(nodegraph::NodePropertyReader& properties,
                          AnimationReferenceSink& references) noexcept {
    auto curve = properties.ReadGuid("curve", Guid{});
    return curve ? references.Add(AnimationReferenceKind::Curve, curve.Value())
                 : Result<void>::Failure(curve.Error());
}

void EvaluateCurve(AnimationValueContext& context, const void* settings, ValueInputs inputs,
                   ValueOutputs outputs) noexcept {
    const TangentCurve& curve = context.Curve(static_cast<const CurveSettings*>(settings)->curve);
    outputs[0] = AnimationValueSlot::FromFloat(curve.Evaluate(inputs[0].AsFloat()));
}

constexpr AnimationNodeType CurveNode() noexcept {
    AnimationNodeType type = ValueNode("Animation.Curve", "Curve Asset", "Math|Float",
                                       ConvertPins<ConversionPin::Float, ConversionPin::Float>,
                                       &EvaluateCurve, "Reads a curve asset at the input value.");
    type.properties = &GeneratedType<AnimationCurveProperties>::Schema;
    type.settingsSize = sizeof(CurveSettings);
    type.settingsAlign = alignof(CurveSettings);
    type.readSettings = &ReadAnimationSettings<CurveSettings, &ReadCurve>;
    type.collectReferences = &CollectCurve;
    return type;
}

constexpr StringView ConvertCategory = "Math|Convert";

constexpr AnimationNodeType ConversionTable[] = {
    ValueNode("Animation.Truncate", "Truncate", ConvertCategory,
              ConvertPins<ConversionPin::Float, ConversionPin::Int>, &Truncate,
              "Drops the part after the decimal point."),
    ValueNode("Animation.Floor", "Floor", ConvertCategory,
              ConvertPins<ConversionPin::Float, ConversionPin::Int>, &Floor,
              "Rounds down to an integer."),
    ValueNode("Animation.Round", "Round", ConvertCategory,
              ConvertPins<ConversionPin::Float, ConversionPin::Int>, &Round,
              "Rounds to the nearest integer. Halves round up."),
    ValueNode("Animation.Convert.BoolToInt", "Boolean to Integer", ConvertCategory,
              ConvertPins<ConversionPin::Bool, ConversionPin::Int>, &BoolToInt),
    ValueNode("Animation.Convert.BoolToFloat", "Boolean to Float", ConvertCategory,
              ConvertPins<ConversionPin::Bool, ConversionPin::Float>, &BoolToFloat),
    ValueNode("Animation.Convert.IntToFloat", "Integer to Float", ConvertCategory,
              ConvertPins<ConversionPin::Int, ConversionPin::Float>, &IntToFloat),
    CurveNode(),
};

} // namespace

Span<const AnimationNodeType> ConversionNodes() noexcept {
    return ConversionTable;
}

} // namespace rocks::animation_nodes
