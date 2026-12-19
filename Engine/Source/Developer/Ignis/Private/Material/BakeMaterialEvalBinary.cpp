#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"

#include <Platform/PlatformMath.h>

// 이항·삼항 연산이다(Docs/Design/Ignis 14.9.2절 "값의 뜻"·"정의되지 않은 경우의 고정값"). 원문
// 철자는 MaterialSourceWriter BinaryOperator·BinaryFunction이고, 함수 형태의 내림은 DXC(UE
// ShaderConductor HLOperationLower.cpp·HLMatrixLowerPass.cpp)를 따른다. 곱한 뒤 더하는 식은 모두
// 반올림 두 번이다(FMA 축약 없음 — -ffp-contract=off, DXIL FMad·Dot는 축약을 정하지 않는다).
namespace rocks::bake_material_binary {

namespace {

using bake_material::BakeMaterialEvalContext;
using bake_material::BakeMaterialSlot;
using bake_material::EvalBits;
using bake_material::EvalFloat;
using material::IrOp;
using material::IrScalar;
using material::IrValue;

constexpr uint32 ShiftMask = 31;
constexpr uint32 AllBits = 0xFFFFFFFFu;
constexpr uint32 SignedMinimumBits = 0x80000000u;

bool FloatCompare(IrOp op, float a, float b) noexcept {
    switch (op) {
    case IrOp::Equals:
        return a == b;
    case IrOp::NotEquals:
        // HLSL !=는 fcmp une다(NaN이면 참).
        return a != b;
    case IrOp::GreaterThan:
        return a > b;
    case IrOp::GreaterThanOrEquals:
        return a >= b;
    case IrOp::LessThan:
        return a < b;
    default:
        return a <= b;
    }
}

template <typename T>
bool OrderedCompare(IrOp op, T a, T b) noexcept {
    switch (op) {
    case IrOp::Equals:
        return a == b;
    case IrOp::NotEquals:
        return a != b;
    case IrOp::GreaterThan:
        return a > b;
    case IrOp::GreaterThanOrEquals:
        return a >= b;
    case IrOp::LessThan:
        return a < b;
    default:
        return a <= b;
    }
}

bool IsCompare(IrOp op) noexcept {
    return op == IrOp::Equals || op == IrOp::NotEquals || op == IrOp::GreaterThan ||
           op == IrOp::GreaterThanOrEquals || op == IrOp::LessThan || op == IrOp::LessThanOrEquals;
}

float FloatArithmetic(IrOp op, float a, float b) noexcept {
    switch (op) {
    case IrOp::Add:
        return a + b;
    case IrOp::Subtract:
        return a - b;
    case IrOp::Multiply:
        return a * b;
    case IrOp::Divide:
        return a / b;
    case IrOp::Modulo:
        // float %는 DXC가 펼치지 않는 frem이다. 정확한 나머지(C fmod 뜻 — 결과가 float로
        // 정확하다)다 (14.9.2절 "나머지").
        return static_cast<float>(deterministic::Fmod(a, b));
    case IrOp::Max:
        return bake_material::EvalMax(a, b);
    default:
        return bake_material::EvalMin(a, b);
    }
}

// 정수 이항이다(2의 보수 wrap). 0 나누기·INT_MIN / −1은 14.9.2절 고정값이다.
uint32 IntegerArithmetic(IrOp op, bool isSigned, uint32 a, uint32 b) noexcept {
    const int32 sa = static_cast<int32>(a);
    const int32 sb = static_cast<int32>(b);
    switch (op) {
    case IrOp::Add:
        return a + b;
    case IrOp::Subtract:
        return a - b;
    case IrOp::Multiply:
        return a * b;
    case IrOp::Divide:
        if (b == 0) {
            // D3D udiv 규칙(모든 bit 1). signed도 같은 bit(−1)다.
            return AllBits;
        }

        if (!isSigned) {
            return a / b;
        }

        if (a == SignedMinimumBits && sb == -1) {
            return SignedMinimumBits;
        }

        return static_cast<uint32>(sa / sb);
    case IrOp::Modulo:
        if (b == 0) {
            return AllBits;
        }

        if (!isSigned) {
            return a % b;
        }

        if (a == SignedMinimumBits && sb == -1) {
            return 0;
        }

        return static_cast<uint32>(sa % sb);
    case IrOp::Max:
        return isSigned ? static_cast<uint32>(sa > sb ? sa : sb) : (a > b ? a : b);
    default:
        return isSigned ? static_cast<uint32>(sa < sb ? sa : sb) : (a < b ? a : b);
    }
}

uint32 Bitwise(IrOp op, bool isSigned, uint32 a, uint32 b) noexcept {
    switch (op) {
    case IrOp::BitwiseAnd:
        return a & b;
    case IrOp::BitwiseOr:
        return a | b;
    case IrOp::BitwiseXor:
        return a ^ b;
    case IrOp::BitShiftLeft:
        // 시프트 폭은 하위 5 bit다(D3D 규칙 — DXC가 and 31을 넣는다).
        return a << (b & ShiftMask);
    default:
        return isSigned ? static_cast<uint32>(static_cast<int32>(a) >> (b & ShiftMask))
                        : a >> (b & ShiftMask);
    }
}

// 성분 순서대로 곱해 더한다(DXIL Dot2·3·4, 성분 하나면 곱 — DXC TranslateFDot).
float Dot(const uint32* a, const uint32* b, uint32 components) noexcept {
    float sum = EvalFloat(a[0]) * EvalFloat(b[0]);
    for (uint32 component = 1; component < components; ++component) {
        sum = sum + EvalFloat(a[component]) * EvalFloat(b[component]);
    }

    return sum;
}

// DXC TranslateFMod: div = x / y, frc = frac(|div|), (div ≥ −div ? frc : −frc) × y.
float Fmod(float x, float y) noexcept {
    const float div = x / y;
    const bool nonNegative = div >= -div;
    const float frc = bake_material::EvalFrac(bake_material::EvalAbs(div));
    return (nonNegative ? frc : -frc) * y;
}

} // namespace

} // namespace rocks::bake_material_binary

namespace rocks::bake_material {

Result<void> OpCompare(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    namespace binary = bake_material_binary;
    const material::IrOp op = value.op;
    if (!binary::IsCompare(op)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    switch (context.OperandValue(value, 0).type.scalar) {
    case material::IrScalar::Float:
        EvalMap2(context, value, out, [op](uint32 a, uint32 b) noexcept {
            return binary::FloatCompare(op, EvalFloat(a), EvalFloat(b)) ? 1u : 0u;
        });
        return Result<void>::Success();
    case material::IrScalar::Int:
        EvalMap2(context, value, out, [op](uint32 a, uint32 b) noexcept {
            return binary::OrderedCompare(op, static_cast<int32>(a), static_cast<int32>(b)) ? 1u
                                                                                            : 0u;
        });
        return Result<void>::Success();
    case material::IrScalar::UInt:
        EvalMap2(context, value, out, [op](uint32 a, uint32 b) noexcept {
            return binary::OrderedCompare(op, a, b) ? 1u : 0u;
        });
        return Result<void>::Success();
    case material::IrScalar::Bool:
        if (op != material::IrOp::Equals && op != material::IrOp::NotEquals) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        EvalMap2(context, value, out, [op](uint32 a, uint32 b) noexcept {
            const bool same = (a != 0) == (b != 0);
            return (op == material::IrOp::Equals) == same ? 1u : 0u;
        });
        return Result<void>::Success();
    case material::IrScalar::Double:
        return OpDoubleCompare(context, value, out);
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

Result<void> OpLogical(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    // MaterialAnd·MaterialOr(and·or 또는 &&·|| — 값은 같다, 피연산자에 부작용이 없다).
    if (value.op == material::IrOp::And) {
        EvalMap2(context, value, out,
                 [](uint32 a, uint32 b) noexcept { return (a != 0 && b != 0) ? 1u : 0u; });
    } else {
        EvalMap2(context, value, out,
                 [](uint32 a, uint32 b) noexcept { return (a != 0 || b != 0) ? 1u : 0u; });
    }

    return Result<void>::Success();
}

Result<void> OpArithmetic(const BakeMaterialEvalContext& context, const material::IrValue& value,
                          BakeMaterialSlot out) noexcept {
    namespace binary = bake_material_binary;
    const material::IrOp op = value.op;
    switch (context.OperandValue(value, 0).type.scalar) {
    case material::IrScalar::Float:
        EvalMapFloat2(context, value, out, [op](float a, float b) noexcept {
            return binary::FloatArithmetic(op, a, b);
        });
        return Result<void>::Success();
    case material::IrScalar::Int:
    case material::IrScalar::UInt: {
        const bool isSigned = context.OperandValue(value, 0).type.scalar == material::IrScalar::Int;
        EvalMap2(context, value, out, [op, isSigned](uint32 a, uint32 b) noexcept {
            return binary::IntegerArithmetic(op, isSigned, a, b);
        });
        return Result<void>::Success();
    }
    case material::IrScalar::Double:
        return OpDoubleBinary(context, value, out);
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

Result<void> OpBitwise(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    const material::IrOp op = value.op;
    const bool isSigned = context.OperandValue(value, 0).type.scalar == material::IrScalar::Int;
    EvalMap2(context, value, out, [op, isSigned](uint32 a, uint32 b) noexcept {
        return bake_material_binary::Bitwise(op, isSigned, a, b);
    });
    return Result<void>::Success();
}

Result<void> OpCross(const BakeMaterialEvalContext& context, const material::IrValue& value,
                     BakeMaterialSlot out) noexcept {
    // DXC TranslateCross: (a.y b.z − a.z b.y, a.z b.x − a.x b.z, a.x b.y − a.y b.x).
    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* a = left.Lane(lane);
        const uint32* b = right.Lane(lane);
        const float ax = EvalFloat(a[0]);
        const float ay = EvalFloat(a[1]);
        const float az = EvalFloat(a[2]);
        const float bx = EvalFloat(b[0]);
        const float by = EvalFloat(b[1]);
        const float bz = EvalFloat(b[2]);
        uint32* result = out.Lane(lane);
        result[0] = EvalBits(ay * bz - az * by);
        result[1] = EvalBits(az * bx - ax * bz);
        result[2] = EvalBits(ax * by - ay * bx);
    }

    return Result<void>::Success();
}

Result<void> OpDistance(const BakeMaterialEvalContext& context, const material::IrValue& value,
                        BakeMaterialSlot out) noexcept {
    // DXC: length(a − b). 성분 하나면 fabs다.
    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const uint32 components = context.OperandValue(value, 0).type.components;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* a = left.Lane(lane);
        const uint32* b = right.Lane(lane);
        float result = 0.0f;
        if (components == 1) {
            result = EvalAbs(EvalFloat(a[0]) - EvalFloat(b[0]));
        } else {
            const float first = EvalFloat(a[0]) - EvalFloat(b[0]);
            float sum = first * first;
            for (uint32 component = 1; component < components; ++component) {
                const float difference = EvalFloat(a[component]) - EvalFloat(b[component]);
                sum = sum + difference * difference;
            }

            result = platform::PlatformMath::Sqrt(sum);
        }

        out.Lane(lane)[0] = EvalBits(result);
    }

    return Result<void>::Success();
}

Result<void> OpDot(const BakeMaterialEvalContext& context, const material::IrValue& value,
                   BakeMaterialSlot out) noexcept {
    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const uint32 components = context.OperandValue(value, 0).type.components;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        out.Lane(lane)[0] =
            EvalBits(bake_material_binary::Dot(left.Lane(lane), right.Lane(lane), components));
    }

    return Result<void>::Success();
}

Result<void> OpFmod(const BakeMaterialEvalContext& context, const material::IrValue& value,
                    BakeMaterialSlot out) noexcept {
    EvalMapFloat2(context, value, out, bake_material_binary::Fmod);
    return Result<void>::Success();
}

Result<void> OpStep(const BakeMaterialEvalContext& context, const material::IrValue& value,
                    BakeMaterialSlot out) noexcept {
    // step(edge, x) — DXC TranslateStep: x < edge ? 0 : 1(NaN이면 1).
    EvalMapFloat2(context, value, out,
                  [](float edge, float x) noexcept { return x < edge ? 0.0f : 1.0f; });
    return Result<void>::Success();
}

Result<void> OpMatrixMultiply(const BakeMaterialEvalContext& context,
                              const material::IrValue& value, BakeMaterialSlot out) noexcept {
    // mul(a, b) — DXC lowerHLMulIntrinsic: 결과 원소마다 첫 곱 뒤 mad(a, b, acc)를 차례로 쌓는다.
    // 행 벡터 × 행렬이면 a는 1행이다.
    const BakeMaterialSlot& left = context.Operand(value, 0);
    const BakeMaterialSlot& right = context.Operand(value, 1);
    const material::IrType leftType = context.OperandValue(value, 0).type;
    const material::IrType rightType = context.OperandValue(value, 1).type;
    const uint32 rows = leftType.IsMatrix() ? leftType.rows : 1;
    const uint32 inner = leftType.components;
    const uint32 columns = rightType.components;
    if (inner != rightType.rows) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* a = left.Lane(lane);
        const uint32* b = right.Lane(lane);
        uint32* result = out.Lane(lane);
        for (uint32 row = 0; row < rows; ++row) {
            for (uint32 column = 0; column < columns; ++column) {
                float sum = EvalFloat(a[row * inner]) * EvalFloat(b[column]);
                for (uint32 k = 1; k < inner; ++k) {
                    sum = EvalFloat(a[row * inner + k]) * EvalFloat(b[k * columns + column]) + sum;
                }

                result[row * columns + column] = EvalBits(sum);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> OpTernary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    const material::IrScalar scalar = context.OperandValue(value, 0).type.scalar;
    switch (value.op) {
    case material::IrOp::Clamp:
        // 원문 min(max(x, low), high)이다.
        if (scalar == material::IrScalar::Float) {
            EvalMapFloat3(context, value, out, [](float x, float low, float high) noexcept {
                return EvalMin(EvalMax(x, low), high);
            });
        } else {
            const bool isSigned = scalar == material::IrScalar::Int;
            EvalMap3(context, value, out, [isSigned](uint32 x, uint32 low, uint32 high) noexcept {
                const uint32 raised =
                    bake_material_binary::IntegerArithmetic(material::IrOp::Max, isSigned, x, low);
                return bake_material_binary::IntegerArithmetic(material::IrOp::Min, isSigned,
                                                               raised, high);
            });
        }

        return Result<void>::Success();
    case material::IrOp::Lerp:
        // DXC TranslateLerp: x + s × (y − x).
        EvalMapFloat3(context, value, out,
                      [](float x, float y, float s) noexcept { return x + s * (y - x); });
        return Result<void>::Success();
    case material::IrOp::Smoothstep:
        // DXC TranslateSmoothStep: s = saturate((x − min) / (max − min)), s × (s × (3 − s × 2)).
        EvalMapFloat3(context, value, out, [](float low, float high, float x) noexcept {
            const float s = EvalSaturate((x - low) / (high - low));
            return s * (s * (3.0f - s * 2.0f));
        });
        return Result<void>::Success();
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

} // namespace rocks::bake_material
