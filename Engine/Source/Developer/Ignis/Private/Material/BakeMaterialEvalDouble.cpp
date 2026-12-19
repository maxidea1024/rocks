#include "BakeMaterialDoubleMath.h"
#include "BakeMaterialEvalFunctions.h"

#include <MaterialCompiler/MaterialIrTextureSample.h>

// Double 연산이다(Docs/Design/Ignis 14.9.2절 "형" — 원문 MaterialDouble.rsh 함수, 철자는
// MaterialSourceWriter DoubleFunction). 원문 생성기가 함수를 두지 않는 Double 연산(Sign·Frac·
// Saturate 등)은 번역이 NotYetLowered로 막으므로 여기 오면 계약 위반이다.
namespace rocks::bake_material_double {

namespace {

using bake_material::BakeMaterialEvalContext;
using bake_material::BakeMaterialSlot;
using bake_material::MaterialDoubleParts;
using material::IrOp;
using material::IrValue;

// MaterialDoubleFloor·Ceil·Round·Truncate: IntegerTile 뒤 offset만 내림·올림·반올림·자르기다.
MaterialDoubleParts Rounded(MaterialDoubleParts value, float (*round)(float) noexcept) noexcept {
    const MaterialDoubleParts whole = bake_material::EvalDoubleIntegerTile(value);
    return {whole.tile, round(whole.offset)};
}

bool Unary(IrOp op, MaterialDoubleParts value, MaterialDoubleParts& out) noexcept {
    switch (op) {
    case IrOp::Negate:
        out = bake_material::EvalDoubleNegate(value);
        return true;
    case IrOp::Abs:
        out = bake_material::EvalDoubleAbs(value);
        return true;
    case IrOp::Floor:
        out = Rounded(value, bake_material::EvalFloor);
        return true;
    case IrOp::Ceil:
        out = Rounded(value, bake_material::EvalCeil);
        return true;
    case IrOp::Round:
        out = Rounded(value, bake_material::EvalRound);
        return true;
    case IrOp::Truncate:
        out = Rounded(value, bake_material::EvalTrunc);
        return true;
    default:
        return false;
    }
}

bool Binary(IrOp op, MaterialDoubleParts left, MaterialDoubleParts right,
            MaterialDoubleParts& out) noexcept {
    switch (op) {
    case IrOp::Add:
        out = bake_material::EvalDoubleAdd(left, right);
        return true;
    case IrOp::Subtract:
        out = bake_material::EvalDoubleSubtract(left, right);
        return true;
    case IrOp::Multiply:
        out = bake_material::EvalDoubleMultiply(left, right);
        return true;
    case IrOp::Divide:
        out = bake_material::EvalDoubleDivide(left, right);
        return true;
    case IrOp::Min:
        out = bake_material::EvalDoubleMin(left, right);
        return true;
    case IrOp::Max:
        out = bake_material::EvalDoubleMax(left, right);
        return true;
    default:
        return false;
    }
}

// MaterialDoubleLess 등: (tileL − tileR) × T <op> offsetR − offsetL.
bool Compare(IrOp op, MaterialDoubleParts left, MaterialDoubleParts right) noexcept {
    const float a = bake_material::EvalDoubleCompareLeft(left, right);
    const float b = bake_material::EvalDoubleCompareRight(left, right);
    switch (op) {
    case IrOp::LessThan:
        return a < b;
    case IrOp::LessThanOrEquals:
        return a <= b;
    case IrOp::GreaterThan:
        return a > b;
    case IrOp::GreaterThanOrEquals:
        return a >= b;
    case IrOp::Equals:
        return a == b;
    default:
        return a != b;
    }
}

bool IsCompare(IrOp op) noexcept {
    return op == IrOp::Equals || op == IrOp::NotEquals || op == IrOp::GreaterThan ||
           op == IrOp::GreaterThanOrEquals || op == IrOp::LessThan || op == IrOp::LessThanOrEquals;
}

} // namespace

} // namespace rocks::bake_material_double

namespace rocks::bake_material {

Result<void> OpDoubleUnary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                           BakeMaterialSlot out) noexcept {
    MaterialDoubleParts probe;
    if (!bake_material_double::Unary(value.op, probe, probe)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            MaterialDoubleParts result;
            bake_material_double::Unary(value.op, EvalReadDouble(source.Lane(lane), component),
                                        result);
            EvalWriteDouble(out.Lane(lane), component, result);
        }
    }

    return Result<void>::Success();
}

Result<void> OpDoubleBinary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                            BakeMaterialSlot out) noexcept {
    MaterialDoubleParts probe;
    if (!bake_material_double::Binary(value.op, probe, probe, probe)) {
        // Modulo는 IrBuilder가 Double에 허용하지 않는다.
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            MaterialDoubleParts result;
            bake_material_double::Binary(value.op, EvalReadDouble(left.Lane(lane), component),
                                         EvalReadDouble(right.Lane(lane), component), result);
            EvalWriteDouble(out.Lane(lane), component, result);
        }
    }

    return Result<void>::Success();
}

Result<void> OpDoubleCompare(const BakeMaterialEvalContext& context, const material::IrValue& value,
                             BakeMaterialSlot out) noexcept {
    if (!bake_material_double::IsCompare(value.op)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            out.Lane(lane)[component] =
                bake_material_double::Compare(value.op, EvalReadDouble(left.Lane(lane), component),
                                              EvalReadDouble(right.Lane(lane), component))
                    ? 1u
                    : 0u;
        }
    }

    return Result<void>::Success();
}

Result<void> OpAddressDemote(const BakeMaterialEvalContext& context, const material::IrValue& value,
                             BakeMaterialSlot out) noexcept {
    // MaterialDoubleApplyAddressMode(v, mode0, …) — 즉시값 [0]에 성분마다 2 bit 주소 모드.
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        for (uint32 component = 0; component < value.type.components; ++component) {
            const uint32 mode = static_cast<uint32>(
                (value.immediate[0] >> (component * material::IrAddressModeBits)) &
                material::IrAddressModeMask);
            out.Lane(lane)[component] = EvalBits(
                EvalDoubleApplyAddressMode(EvalReadDouble(source.Lane(lane), component), mode));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
