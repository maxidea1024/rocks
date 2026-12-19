#include "BakeMaterialDoubleMath.h"
#include "BakeMaterialEvalFunctions.h"

#include <Base/NumericLimits.h>
#include <MaterialSchema/MaterialDoubleSplit.h>

// 구조 연산이다(Docs/Design/Ignis 14.9.2절 "연산 규칙"). Double 성분은 (tile, offset) 두 word를 한
// 묶음으로 옮긴다.
namespace rocks::bake_material_structure {

namespace {

using bake_material::BakeMaterialEvalContext;
using bake_material::BakeMaterialSlot;
using bake_material::EvalBits;
using bake_material::EvalComponentWidth;
using bake_material::EvalFloat;
using material::IrScalar;
using material::IrValue;

constexpr uint32 SwizzleBitsPerComponent = 2;
constexpr uint64 SwizzleComponentMask = 3;

void CopyComponent(uint32* target, uint32 targetComponent, const uint32* source,
                   uint32 sourceComponent, uint32 width) noexcept {
    for (uint32 word = 0; word < width; ++word) {
        target[targetComponent * width + word] = source[sourceComponent * width + word];
    }
}

// float 성분 하나를 정수로 바꾼다(14.9.2절 "정의되지 않은 경우의 고정값": NaN은 0, 범위 밖은 그
// 형의 최소·최대, 안쪽은 0 쪽으로 자른다 — HLSL).
uint32 FloatToInteger(float value, bool isSigned) noexcept {
    if (value != value) {
        return 0;
    }

    const double truncated = deterministic::Trunc(value);
    if (isSigned) {
        constexpr double IntLow = -2147483648.0;
        constexpr double IntHigh = 2147483647.0;
        if (truncated <= IntLow) {
            return static_cast<uint32>(NumericLimits<int32>::Min());
        }

        if (truncated >= IntHigh) {
            return static_cast<uint32>(NumericLimits<int32>::Max());
        }

        return static_cast<uint32>(static_cast<int32>(truncated));
    }

    constexpr double UIntHigh = 4294967295.0;
    if (truncated <= 0.0) {
        return 0;
    }

    if (truncated >= UIntHigh) {
        return NumericLimits<uint32>::Max();
    }

    return static_cast<uint32>(truncated);
}

// Double이 아닌 성분 하나를 float로 읽는다(HLSL (floatN) 변환 — Bool은 1·0).
float ScalarToFloat(uint32 word, IrScalar scalar) noexcept {
    switch (scalar) {
    case IrScalar::Int:
        return static_cast<float>(static_cast<int32>(word));
    case IrScalar::UInt:
        return static_cast<float>(word);
    case IrScalar::Bool:
        return word != 0 ? 1.0f : 0.0f;
    default:
        return EvalFloat(word);
    }
}

// 성분 하나를 바꾼다. Double 원본은 MaterialDoubleDemote 뒤 float 규칙(원문 (T)Demote(x)), Double
// 대상은 float로 바꾼 뒤 MaterialDoublePromote다(원문 Promote((floatN)x)).
void ConvertComponent(const uint32* source, uint32 component, IrScalar from, IrScalar to,
                      uint32* target) noexcept {
    if (to == IrScalar::Double) {
        const float value =
            from == IrScalar::Double
                ? bake_material::EvalDoubleDemote(bake_material::EvalReadDouble(source, component))
                : ScalarToFloat(source[component], from);
        bake_material::EvalWriteDouble(target, component, bake_material::EvalDoublePromote(value));
        return;
    }

    uint32 word = source[component];
    IrScalar origin = from;
    if (from == IrScalar::Double) {
        word = EvalBits(
            bake_material::EvalDoubleDemote(bake_material::EvalReadDouble(source, component)));
        origin = IrScalar::Float;
    }

    switch (to) {
    case IrScalar::Float:
        target[component] = EvalBits(ScalarToFloat(word, origin));
        return;
    case IrScalar::Int:
    case IrScalar::UInt:
        if (origin == IrScalar::Float) {
            target[component] = FloatToInteger(EvalFloat(word), to == IrScalar::Int);
        } else if (origin == IrScalar::Bool) {
            target[component] = word != 0 ? 1u : 0u;
        } else {
            // int ↔ uint는 bit 그대로다(HLSL).
            target[component] = word;
        }

        return;
    case IrScalar::Bool:
        // float는 x != 0(NaN은 참 — DXC fcmp une), 정수는 0이 아니면 참이다.
        target[component] =
            origin == IrScalar::Float ? (EvalFloat(word) != 0.0f ? 1u : 0u) : (word != 0 ? 1u : 0u);
        return;
    default:
        target[component] = 0;
        return;
    }
}

} // namespace

} // namespace rocks::bake_material_structure

namespace rocks::bake_material {

Result<void> OpConstant(const BakeMaterialEvalContext& context, const material::IrValue& value,
                        BakeMaterialSlot out) noexcept {
    if (value.type.IsMatrix() || value.type.IsOpaque()) {
        // 행렬·자원 상수는 IR에 없다(MaterialIrValue.h — 즉시값은 성분 넷).
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        uint32* result = out.Lane(lane);
        for (uint32 component = 0; component < value.type.components; ++component) {
            const uint64 bits = value.immediate[component];
            if (value.type.scalar == material::IrScalar::Double) {
                // 원문 생성기의 DoubleLiteral·런타임 상수 프로그램과 같은 분할이다(14.9.2절 "형").
                double number = 0.0;
                platform::MemoryCopy(&number, &bits, sizeof(number));
                EvalWriteDouble(result, component, material::SplitMaterialDouble(number));
            } else {
                result[component] = static_cast<uint32>(bits);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> OpSplat(const BakeMaterialEvalContext& context, const material::IrValue& value,
                     BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 width = EvalComponentWidth(value.type);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            bake_material_structure::CopyComponent(out.Lane(lane), component, source.Lane(lane), 0,
                                                   width);
        }
    }

    return Result<void>::Success();
}

Result<void> OpSwizzle(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 sourceComponents = context.OperandValue(value, 0).type.components;
    const uint32 width = EvalComponentWidth(value.type);
    uint32 picks[material::MaxIrComponents] = {};
    for (uint32 component = 0; component < value.type.components; ++component) {
        picks[component] = static_cast<uint32>(
            (value.immediate[0] >> (component * bake_material_structure::SwizzleBitsPerComponent)) &
            bake_material_structure::SwizzleComponentMask);
        if (picks[component] >= sourceComponents) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            bake_material_structure::CopyComponent(out.Lane(lane), component, source.Lane(lane),
                                                   picks[component], width);
        }
    }

    return Result<void>::Success();
}

Result<void> OpAppend(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const uint32 leftWords = left.width;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        uint32* result = out.Lane(lane);
        const uint32* a = left.Lane(lane);
        const uint32* b = right.Lane(lane);
        for (uint32 word = 0; word < leftWords; ++word) {
            result[word] = a[word];
        }

        for (uint32 word = 0; word < right.width; ++word) {
            result[leftWords + word] = b[word];
        }
    }

    return Result<void>::Success();
}

Result<void> OpConvert(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const material::IrScalar from = context.OperandValue(value, 0).type.scalar;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            bake_material_structure::ConvertComponent(source.Lane(lane), component, from,
                                                      value.type.scalar, out.Lane(lane));
        }
    }

    return Result<void>::Success();
}

Result<void> OpSelect(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& condition = context.Operand(value, 0);
    const BakeMaterialSlot& whenTrue = context.Operand(value, 1);
    const BakeMaterialSlot& whenFalse = context.Operand(value, 2);
    const uint32 conditionComponents = context.OperandValue(value, 0).type.components;
    if (conditionComponents != 1 && value.type.IsMatrix()) {
        // 행렬은 스칼라 조건만이다(HLSL — 성분 조건은 벡터만).
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 lanes = context.Lanes(out);
    if (conditionComponents == 1) {
        for (uint32 lane = 0; lane < lanes; ++lane) {
            const uint32* chosen =
                condition.Lane(lane)[0] != 0 ? whenTrue.Lane(lane) : whenFalse.Lane(lane);
            uint32* result = out.Lane(lane);
            for (uint32 word = 0; word < out.width; ++word) {
                result[word] = chosen[word];
            }
        }

        return Result<void>::Success();
    }

    const uint32 width = EvalComponentWidth(value.type);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* mask = condition.Lane(lane);
        for (uint32 component = 0; component < value.type.components; ++component) {
            const uint32* chosen =
                mask[component] != 0 ? whenTrue.Lane(lane) : whenFalse.Lane(lane);
            bake_material_structure::CopyComponent(out.Lane(lane), component, chosen, component,
                                                   width);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
