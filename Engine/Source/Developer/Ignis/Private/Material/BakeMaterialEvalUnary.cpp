#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"

#include <Platform/PlatformMath.h>

// 단항 산술이다(Docs/Design/Ignis 14.9.2절 "값의 뜻"). 원문 철자는 MaterialSourceWriter
// UnaryFunction이고, 내림은 DXC(UE ShaderConductor HLOperationLower.cpp)를 따른다.
namespace rocks::bake_material_unary {

namespace {

using bake_material::BakeMaterialEvalContext;
using bake_material::BakeMaterialSlot;
using bake_material::EvalBits;
using bake_material::EvalFloat;
using material::IrOp;
using material::IrScalar;
using material::IrValue;

constexpr uint32 FloatMagnitudeMask = 0x7FFFFFFFu;
constexpr uint32 FloatInfinityBits = 0x7F800000u;

// 1/sqrt(x)를 binary64로 계산해 한 번 반올림한다(DXIL Rsqrt — IGD48). +0은 +Inf, −0은 −Inf다.
float Rsqrt(float x) noexcept {
    return static_cast<float>(1.0 / platform::PlatformMath::Sqrt(static_cast<double>(x)));
}

// float 성분 단항이다. 처리하지 않는 연산이면 false다.
bool FloatUnary(const BakeMaterialEvalContext& context, const IrValue& value,
                BakeMaterialSlot out) noexcept {
    switch (value.op) {
    case IrOp::Negate:
        bake_material::EvalMapFloat1(context, value, out, [](float x) noexcept { return -x; });
        return true;
    case IrOp::Abs:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalAbs);
        return true;
    case IrOp::Ceil:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalCeil);
        return true;
    case IrOp::Floor:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalFloor);
        return true;
    case IrOp::Frac:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalFrac);
        return true;
    case IrOp::Round:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalRound);
        return true;
    case IrOp::Truncate:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalTrunc);
        return true;
    case IrOp::Saturate:
        bake_material::EvalMapFloat1(context, value, out, bake_material::EvalSaturate);
        return true;
    case IrOp::Sign:
        // 원문 (T)sign(x)이다(int 결과를 float로).
        bake_material::EvalMapFloat1(context, value, out, [](float x) noexcept {
            return static_cast<float>(bake_material::EvalSignOf(x));
        });
        return true;
    case IrOp::Reciprocal:
        // 원문 (1.0 / x)이다.
        bake_material::EvalMapFloat1(context, value, out,
                                     [](float x) noexcept { return 1.0f / x; });
        return true;
    case IrOp::Rsqrt:
        bake_material::EvalMapFloat1(context, value, out, Rsqrt);
        return true;
    case IrOp::Sqrt:
        bake_material::EvalMapFloat1(
            context, value, out, [](float x) noexcept { return platform::PlatformMath::Sqrt(x); });
        return true;
    case IrOp::IsNan:
        // MaterialIsNan·IsInf·IsFinite: (asuint(x) & 0x7fffffff)와 무한대 bit의 비교다
        // (MaterialCommon.rsh — FTZ와 관계없는 bit 검사).
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept {
            return (x & FloatMagnitudeMask) > FloatInfinityBits ? 1u : 0u;
        });
        return true;
    case IrOp::IsInf:
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept {
            return (x & FloatMagnitudeMask) == FloatInfinityBits ? 1u : 0u;
        });
        return true;
    case IrOp::IsFinite:
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept {
            return (x & FloatMagnitudeMask) < FloatInfinityBits ? 1u : 0u;
        });
        return true;
    default:
        return false;
    }
}

// Int·UInt 성분 단항이다(2의 보수 wrap). 처리하지 않는 연산이면 false다.
bool IntegerUnary(const BakeMaterialEvalContext& context, const IrValue& value,
                  BakeMaterialSlot out) noexcept {
    switch (value.op) {
    case IrOp::BitwiseNot:
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept { return ~x; });
        return true;
    case IrOp::Negate:
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept { return 0u - x; });
        return true;
    case IrOp::Abs:
        // DXC IMax(x, −x)다(INT_MIN은 그대로).
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept {
            return static_cast<int32>(x) < 0 ? 0u - x : x;
        });
        return true;
    case IrOp::Sign:
        bake_material::EvalMap1(context, value, out, [](uint32 x) noexcept {
            const int32 signedValue = static_cast<int32>(x);
            return static_cast<uint32>(static_cast<int32>(0 < signedValue) -
                                       static_cast<int32>(signedValue < 0));
        });
        return true;
    default:
        return false;
    }
}

} // namespace

} // namespace rocks::bake_material_unary

namespace rocks::bake_material {

Result<void> OpUnary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                     BakeMaterialSlot out) noexcept {
    const material::IrType operand = context.OperandValue(value, 0).type;
    bool handled = false;
    switch (operand.scalar) {
    case material::IrScalar::Float:
        // 행렬은 Negate만 온다(IrBuilder UnaryType).
        handled = bake_material_unary::FloatUnary(context, value, out);
        break;
    case material::IrScalar::Int:
    case material::IrScalar::UInt:
        handled = bake_material_unary::IntegerUnary(context, value, out);
        break;
    case material::IrScalar::Bool:
        if (value.op == material::IrOp::Not) {
            EvalMap1(context, value, out, [](uint32 x) noexcept { return x != 0 ? 0u : 1u; });
            handled = true;
        }

        break;
    case material::IrScalar::Double:
        return OpDoubleUnary(context, value, out);
    default:
        break;
    }

    return handled ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> OpLength(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept {
    // DXC TranslateLength: 성분 하나면 fabs, 아니면 x0·x0부터 차례로 더한 합의 sqrt다.
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 components = context.OperandValue(value, 0).type.components;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* x = source.Lane(lane);
        float result = 0.0f;
        if (components == 1) {
            result = EvalAbs(EvalFloat(x[0]));
        } else {
            float sum = EvalFloat(x[0]) * EvalFloat(x[0]);
            for (uint32 component = 1; component < components; ++component) {
                const float element = EvalFloat(x[component]);
                sum = sum + element * element;
            }

            result = platform::PlatformMath::Sqrt(sum);
        }

        out.Lane(lane)[0] = EvalBits(result);
    }

    return Result<void>::Success();
}

Result<void> OpNormalize(const BakeMaterialEvalContext& context, const material::IrValue& value,
                         BakeMaterialSlot out) noexcept {
    // DXC TranslateNormalize: v × rsqrt(dot(v, v)). dot는 성분 순서대로 곱해 더한다(Dot 연산과
    // 같다).
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 components = value.type.components;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* x = source.Lane(lane);
        float dot = EvalFloat(x[0]) * EvalFloat(x[0]);
        for (uint32 component = 1; component < components; ++component) {
            const float element = EvalFloat(x[component]);
            dot = dot + element * element;
        }

        const float scale = bake_material_unary::Rsqrt(dot);
        uint32* result = out.Lane(lane);
        for (uint32 component = 0; component < components; ++component) {
            result[component] = EvalBits(EvalFloat(x[component]) * scale);
        }
    }

    return Result<void>::Success();
}

Result<void> OpTranspose(const BakeMaterialEvalContext& context, const material::IrValue& value,
                         BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const material::IrType from = context.OperandValue(value, 0).type;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* x = source.Lane(lane);
        uint32* result = out.Lane(lane);
        for (uint32 row = 0; row < from.rows; ++row) {
            for (uint32 column = 0; column < from.components; ++column) {
                result[column * value.type.components + row] = x[row * from.components + column];
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
