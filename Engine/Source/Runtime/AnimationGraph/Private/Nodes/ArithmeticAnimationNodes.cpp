#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/Nodes/AnimationMapRangeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMapRangeProperties.h>
#include <Meta/GeneratedType.h>
#include <Platform/PlatformMath.h>

// 사칙과 범위 계산 노드다(Docs/Design/AnimationGraph 13.4절).
namespace rocks::animation_nodes {

namespace {

using PinType = AnimationPinType;

// 들어오는 범위의 폭이 이보다 작으면 0으로 본다(UE UE_SMALL_NUMBER).
constexpr double RangeSmallNumber = 1.0e-8;

template <PinType Type>
constexpr AnimationNodePin BinaryPins[] = {
    AnimationInputPin("A", Type),
    AnimationInputPin("B", Type),
    AnimationOutputPin("Result", Type),
};

// 곱하기와 나누기의 B는 1에서 시작한다. 새 노드가 곧바로 0을 내거나 0으로 나누지 않는다.
template <PinType Type>
constexpr AnimationNodePin FactorPins[] = {
    AnimationInputPin("A", Type),
    AnimationInputPin(
        "B", Type,
        Type == PinType::Int ? AnimationValueSlot::FromInt(1)
        : Type == PinType::Float
            ? AnimationValueSlot::FromFloat(1.0f)
            : AnimationValueSlot::FromFloat(1.0f, 1.0f, Type == PinType::Vec3 ? 1.0f : 0.0f)),
    AnimationOutputPin("Result", Type),
};

template <PinType Type>
constexpr AnimationNodePin ClampPins[] = {
    AnimationInputPin("Value", Type),
    AnimationInputPin("Min", Type),
    AnimationInputPin("Max", Type,
                      Type == PinType::Int ? AnimationValueSlot::FromInt(1)
                                           : AnimationValueSlot::FromFloat(1.0f)),
    AnimationOutputPin("Result", Type),
};

template <PinType Type>
constexpr AnimationNodePin UnaryPins[] = {
    AnimationInputPin("Value", Type),
    AnimationOutputPin("Result", Type),
};

constexpr AnimationNodePin MapRangePins[] = {
    AnimationInputPin("Value", PinType::Float),
    AnimationInputPin("InMin", PinType::Float),
    AnimationInputPin("InMax", PinType::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationInputPin("OutMin", PinType::Float),
    AnimationInputPin("OutMax", PinType::Float, AnimationValueSlot::FromFloat(1.0f)),
    AnimationOutputPin("Result", PinType::Float),
};

// 정수의 넘침은 2의 보수로 감는다.
int32 WrapInt(uint32 value) noexcept {
    return static_cast<int32>(value);
}

struct AddOperation {
    static int32 Int(AnimationValueContext&, int32 a, int32 b) noexcept {
        return WrapInt(static_cast<uint32>(a) + static_cast<uint32>(b));
    }

    static float Float(AnimationValueContext&, float a, float b) noexcept {
        return a + b;
    }
};

struct SubtractOperation {
    static int32 Int(AnimationValueContext&, int32 a, int32 b) noexcept {
        return WrapInt(static_cast<uint32>(a) - static_cast<uint32>(b));
    }

    static float Float(AnimationValueContext&, float a, float b) noexcept {
        return a - b;
    }
};

struct MultiplyOperation {
    static int32 Int(AnimationValueContext&, int32 a, int32 b) noexcept {
        return WrapInt(static_cast<uint32>(a) * static_cast<uint32>(b));
    }

    static float Float(AnimationValueContext&, float a, float b) noexcept {
        return a * b;
    }
};

struct DivideOperation {
    static int32 Int(AnimationValueContext& context, int32 a, int32 b) noexcept {
        if (b == 0) {
            context.ReportInvalid();
            return 0;
        }

        // 최솟값을 -1로 나눈 몫은 int32에 들어가지 않는다. 감으면 최솟값이다.
        return b == -1 ? WrapInt(0u - static_cast<uint32>(a)) : a / b;
    }

    static float Float(AnimationValueContext& context, float a, float b) noexcept {
        if (b == 0.0f) {
            context.ReportInvalid();
            return 0.0f;
        }

        return a / b;
    }
};

struct MinOperation {
    static int32 Int(AnimationValueContext&, int32 a, int32 b) noexcept {
        return a < b ? a : b;
    }

    static float Float(AnimationValueContext&, float a, float b) noexcept {
        return a < b ? a : b;
    }
};

struct MaxOperation {
    static int32 Int(AnimationValueContext&, int32 a, int32 b) noexcept {
        return a > b ? a : b;
    }

    static float Float(AnimationValueContext&, float a, float b) noexcept {
        return a > b ? a : b;
    }
};

template <typename Operation>
void IntBinary(AnimationValueContext& context, const void*, ValueInputs inputs,
               ValueOutputs outputs) noexcept {
    outputs[0] =
        AnimationValueSlot::FromInt(Operation::Int(context, inputs[0].AsInt(), inputs[1].AsInt()));
}

template <typename Operation>
void FloatBinary(AnimationValueContext& context, const void*, ValueInputs inputs,
                 ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(
        Operation::Float(context, inputs[0].AsFloat(), inputs[1].AsFloat()));
}

template <typename Operation, uint32 Count>
void VectorBinary(AnimationValueContext& context, const void*, ValueInputs inputs,
                  ValueOutputs outputs) noexcept {
    float result[AnimationValueSlot::ComponentCount] = {};
    for (uint32 index = 0; index < Count; ++index) {
        result[index] =
            Operation::Float(context, inputs[0].Component(index), inputs[1].Component(index));
    }

    outputs[0] = AnimationValueSlot::FromFloat(result[0], result[1], result[2]);
}

// 나누는 쪽의 성분이 하나라도 0이면 결과 전체가 0이다(UE Divide_VectorVector).
template <uint32 Count>
void VectorDivide(AnimationValueContext& context, const void* settings, ValueInputs inputs,
                  ValueOutputs outputs) noexcept {
    for (uint32 index = 0; index < Count; ++index) {
        if (inputs[1].Component(index) == 0.0f) {
            context.ReportInvalid();
            outputs[0] = AnimationValueSlot();
            return;
        }
    }

    VectorBinary<DivideOperation, Count>(context, settings, inputs, outputs);
}

// 최소가 최대보다 크면 최소가 나온다(UE FMath::Clamp).
void ClampInt(AnimationValueContext& context, const void*, ValueInputs inputs,
              ValueOutputs outputs) noexcept {
    const int32 upper = MinOperation::Int(context, inputs[0].AsInt(), inputs[2].AsInt());
    outputs[0] = AnimationValueSlot::FromInt(MaxOperation::Int(context, upper, inputs[1].AsInt()));
}

void ClampFloat(AnimationValueContext& context, const void*, ValueInputs inputs,
                ValueOutputs outputs) noexcept {
    const float upper = MinOperation::Float(context, inputs[0].AsFloat(), inputs[2].AsFloat());
    outputs[0] =
        AnimationValueSlot::FromFloat(MaxOperation::Float(context, upper, inputs[1].AsFloat()));
}

// 최솟값은 부호를 바꿀 수 없어 그대로다.
void AbsInt(AnimationValueContext&, const void*, ValueInputs inputs,
            ValueOutputs outputs) noexcept {
    const int32 value = inputs[0].AsInt();
    outputs[0] =
        AnimationValueSlot::FromInt(value < 0 ? WrapInt(0u - static_cast<uint32>(value)) : value);
}

void AbsFloat(AnimationValueContext&, const void*, ValueInputs inputs,
              ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(platform::PlatformMath::Abs(inputs[0].AsFloat()));
}

struct MapRangeSettings {
    bool clamp = true;
};

Result<void> ReadMapRange(AnimationSettingsReader& reader, MapRangeSettings& out) noexcept {
    auto clamp = reader.Properties().ReadBool("clamp", true);
    if (!clamp) {
        return Result<void>::Failure(clamp.Error());
    }

    out.clamp = clamp.Value();
    return Result<void>::Success();
}

// 들어오는 범위에 폭이 없으면 최대 이상에서 1, 아니면 0이다(UE FMath::GetRangePct).
void MapRange(AnimationValueContext&, const void* settings, ValueInputs inputs,
              ValueOutputs outputs) noexcept {
    const double value = inputs[0].AsFloat();
    const double inMin = inputs[1].AsFloat();
    const double inMax = inputs[2].AsFloat();
    const double outMin = inputs[3].AsFloat();
    const double outMax = inputs[4].AsFloat();
    const double width = inMax - inMin;
    const bool empty = width <= RangeSmallNumber && width >= -RangeSmallNumber;
    double ratio = empty ? (value >= inMax ? 1.0 : 0.0) : (value - inMin) / width;
    if (static_cast<const MapRangeSettings*>(settings)->clamp) {
        ratio = ratio < 0.0 ? 0.0 : (ratio > 1.0 ? 1.0 : ratio);
    }

    outputs[0] =
        AnimationValueSlot::FromFloat(static_cast<float>(outMin + ratio * (outMax - outMin)));
}

constexpr AnimationNodeType MapRangeNode() noexcept {
    AnimationNodeType type =
        ValueNode("Animation.MapRange", "Map Range", "Math|Float", MapRangePins, &MapRange,
                  "Moves a value from one range to the same place in another range.");
    type.properties = &GeneratedType<AnimationMapRangeProperties>::Schema;
    type.settingsSize = sizeof(MapRangeSettings);
    type.settingsAlign = alignof(MapRangeSettings);
    type.readSettings = &ReadAnimationSettings<MapRangeSettings, &ReadMapRange>;
    return type;
}

constexpr StringView IntMath = "Math|Integer";
constexpr StringView FloatMath = "Math|Float";
constexpr StringView VectorMath = "Math|Vector";

constexpr AnimationNodeType ArithmeticTable[] = {
    ValueNode("Animation.Add.Int", "Add (Integer)", IntMath, BinaryPins<PinType::Int>,
              &IntBinary<AddOperation>),
    ValueNode("Animation.Add.Float", "Add (Float)", FloatMath, BinaryPins<PinType::Float>,
              &FloatBinary<AddOperation>),
    ValueNode("Animation.Add.Vec2", "Add (Vector2)", VectorMath, BinaryPins<PinType::Vec2>,
              &VectorBinary<AddOperation, 2>),
    ValueNode("Animation.Add.Vec3", "Add (Vector3)", VectorMath, BinaryPins<PinType::Vec3>,
              &VectorBinary<AddOperation, 3>),
    ValueNode("Animation.Subtract.Int", "Subtract (Integer)", IntMath, BinaryPins<PinType::Int>,
              &IntBinary<SubtractOperation>),
    ValueNode("Animation.Subtract.Float", "Subtract (Float)", FloatMath, BinaryPins<PinType::Float>,
              &FloatBinary<SubtractOperation>),
    ValueNode("Animation.Subtract.Vec2", "Subtract (Vector2)", VectorMath,
              BinaryPins<PinType::Vec2>, &VectorBinary<SubtractOperation, 2>),
    ValueNode("Animation.Subtract.Vec3", "Subtract (Vector3)", VectorMath,
              BinaryPins<PinType::Vec3>, &VectorBinary<SubtractOperation, 3>),
    ValueNode("Animation.Multiply.Int", "Multiply (Integer)", IntMath, FactorPins<PinType::Int>,
              &IntBinary<MultiplyOperation>),
    ValueNode("Animation.Multiply.Float", "Multiply (Float)", FloatMath, FactorPins<PinType::Float>,
              &FloatBinary<MultiplyOperation>),
    ValueNode("Animation.Multiply.Vec2", "Multiply (Vector2)", VectorMath,
              FactorPins<PinType::Vec2>, &VectorBinary<MultiplyOperation, 2>),
    ValueNode("Animation.Multiply.Vec3", "Multiply (Vector3)", VectorMath,
              FactorPins<PinType::Vec3>, &VectorBinary<MultiplyOperation, 3>),
    ValueNode("Animation.Divide.Int", "Divide (Integer)", IntMath, FactorPins<PinType::Int>,
              &IntBinary<DivideOperation>, "Dividing by zero gives zero."),
    ValueNode("Animation.Divide.Float", "Divide (Float)", FloatMath, FactorPins<PinType::Float>,
              &FloatBinary<DivideOperation>, "Dividing by zero gives zero."),
    ValueNode("Animation.Divide.Vec2", "Divide (Vector2)", VectorMath, FactorPins<PinType::Vec2>,
              &VectorDivide<2>, "Gives zero when any component of B is zero."),
    ValueNode("Animation.Divide.Vec3", "Divide (Vector3)", VectorMath, FactorPins<PinType::Vec3>,
              &VectorDivide<3>, "Gives zero when any component of B is zero."),
    ValueNode("Animation.Min.Int", "Min (Integer)", IntMath, BinaryPins<PinType::Int>,
              &IntBinary<MinOperation>),
    ValueNode("Animation.Min.Float", "Min (Float)", FloatMath, BinaryPins<PinType::Float>,
              &FloatBinary<MinOperation>),
    ValueNode("Animation.Max.Int", "Max (Integer)", IntMath, BinaryPins<PinType::Int>,
              &IntBinary<MaxOperation>),
    ValueNode("Animation.Max.Float", "Max (Float)", FloatMath, BinaryPins<PinType::Float>,
              &FloatBinary<MaxOperation>),
    ValueNode("Animation.Clamp.Int", "Clamp (Integer)", IntMath, ClampPins<PinType::Int>,
              &ClampInt),
    ValueNode("Animation.Clamp.Float", "Clamp (Float)", FloatMath, ClampPins<PinType::Float>,
              &ClampFloat),
    ValueNode("Animation.Abs.Int", "Absolute (Integer)", IntMath, UnaryPins<PinType::Int>, &AbsInt),
    ValueNode("Animation.Abs.Float", "Absolute (Float)", FloatMath, UnaryPins<PinType::Float>,
              &AbsFloat),
    MapRangeNode(),
};

} // namespace

Span<const AnimationNodeType> ArithmeticNodes() noexcept {
    return ArithmeticTable;
}

} // namespace rocks::animation_nodes
