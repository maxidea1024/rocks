#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <Platform/PlatformMath.h>

// 벡터 노드다(Docs/Design/AnimationGraph 13.4절).
namespace rocks::animation_nodes {

namespace {

using VectorPin = AnimationPinType;

template <VectorPin Type>
constexpr AnimationNodePin ScalePins[] = {
    AnimationInputPin("Vector", Type),
    AnimationInputPin("Scale", VectorPin::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationOutputPin("Result", Type),
};

template <VectorPin Type>
constexpr AnimationNodePin LengthPins[] = {
    AnimationInputPin("Vector", Type),
    AnimationOutputPin("Length", VectorPin::Float),
};

constexpr AnimationNodePin MakeVec2Pins[] = {
    AnimationInputPin("X", VectorPin::Float),
    AnimationInputPin("Y", VectorPin::Float),
    AnimationOutputPin("Vector", VectorPin::Vec2),
};

constexpr AnimationNodePin MakeVec3Pins[] = {
    AnimationInputPin("X", VectorPin::Float),
    AnimationInputPin("Y", VectorPin::Float),
    AnimationInputPin("Z", VectorPin::Float),
    AnimationOutputPin("Vector", VectorPin::Vec3),
};

constexpr AnimationNodePin BreakVec2Pins[] = {
    AnimationInputPin("Vector", VectorPin::Vec2),
    AnimationOutputPin("X", VectorPin::Float),
    AnimationOutputPin("Y", VectorPin::Float),
};

constexpr AnimationNodePin BreakVec3Pins[] = {
    AnimationInputPin("Vector", VectorPin::Vec3),
    AnimationOutputPin("X", VectorPin::Float),
    AnimationOutputPin("Y", VectorPin::Float),
    AnimationOutputPin("Z", VectorPin::Float),
};

// Vec2의 셋째 성분은 늘 0이라 셋을 함께 계산해도 된다.
void ScaleVector(AnimationValueContext&, const void*, ValueInputs inputs,
                 ValueOutputs outputs) noexcept {
    const AnimationValueSlot vector = inputs[0];
    const float scale = inputs[1].AsFloat();
    outputs[0] = AnimationValueSlot::FromFloat(
        vector.Component(0) * scale, vector.Component(1) * scale, vector.Component(2) * scale);
}

// 제곱은 float를 넘기 쉬워 double로 계산한다.
void VectorLength(AnimationValueContext&, const void*, ValueInputs inputs,
                  ValueOutputs outputs) noexcept {
    double sum = 0.0;
    for (uint32 index = 0; index < AnimationValueSlot::ComponentCount; ++index) {
        const double component = inputs[0].Component(index);
        sum += component * component;
    }

    outputs[0] =
        AnimationValueSlot::FromFloat(static_cast<float>(platform::PlatformMath::Sqrt(sum)));
}

void MakeVec2(AnimationValueContext&, const void*, ValueInputs inputs,
              ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(inputs[0].AsFloat(), inputs[1].AsFloat());
}

void MakeVec3(AnimationValueContext&, const void*, ValueInputs inputs,
              ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(inputs[0].AsFloat(), inputs[1].AsFloat(),
                                               inputs[2].AsFloat());
}

void BreakVector(AnimationValueContext&, const void*, ValueInputs inputs,
                 ValueOutputs outputs) noexcept {
    for (uint32 index = 0; index < outputs.Size(); ++index) {
        outputs[index] = AnimationValueSlot::FromFloat(inputs[0].Component(index));
    }
}

constexpr StringView VectorCategory = "Math|Vector";

constexpr AnimationNodeType VectorTable[] = {
    ValueNode("Animation.Scale.Vec2", "Scale (Vector2)", VectorCategory, ScalePins<VectorPin::Vec2>,
              &ScaleVector),
    ValueNode("Animation.Scale.Vec3", "Scale (Vector3)", VectorCategory, ScalePins<VectorPin::Vec3>,
              &ScaleVector),
    ValueNode("Animation.Length.Vec2", "Length (Vector2)", VectorCategory,
              LengthPins<VectorPin::Vec2>, &VectorLength),
    ValueNode("Animation.Length.Vec3", "Length (Vector3)", VectorCategory,
              LengthPins<VectorPin::Vec3>, &VectorLength),
    ValueNode("Animation.Make.Vec2", "Make Vector2", VectorCategory, MakeVec2Pins, &MakeVec2),
    ValueNode("Animation.Make.Vec3", "Make Vector3", VectorCategory, MakeVec3Pins, &MakeVec3),
    ValueNode("Animation.Break.Vec2", "Break Vector2", VectorCategory, BreakVec2Pins, &BreakVector),
    ValueNode("Animation.Break.Vec3", "Break Vector3", VectorCategory, BreakVec3Pins, &BreakVector),
};

} // namespace

Span<const AnimationNodeType> VectorNodes() noexcept {
    return VectorTable;
}

} // namespace rocks::animation_nodes
