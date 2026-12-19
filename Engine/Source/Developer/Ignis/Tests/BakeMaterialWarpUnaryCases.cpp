#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 단항 묶음 경우 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "시험 목록" 단항·미분): 연산마다 범위 안
// 값과 특수값 줄(exp·log·log10 — 0·음수·±inf), sin·cos는 [−100π, 100π]만, 정수 연산은 Int·UInt
// 둘 다(고정값 입력은 뺀다), 미분은 quad 안에서 선형인 식만. Double 판은 Double 묶음이다.
namespace rocks::bake_material_warp {

namespace warp_unary_cases_file {

using material::IrOp;
using material::IrScalar;

// 정수 피연산자 범위다(Convert가 정확한 2^24 안).
constexpr float IntegerLimit = 1048576.0f;
// 미분 경우의 선형 식 계수다(이진 소수 — 차분이 정확하다).
constexpr float LinearX = 0.25f;
constexpr float LinearY = -0.125f;
constexpr float LinearBase = 0.5f;

// 피연산자 칸마다 a·x + b·y + c(칸마다 다른 계수 — 픽셀 좌표의 선형 식)다. quad 안 차분이 칸과
// 관계없이 같아 coarse·fine 미분이 같다(14.9.2절 "미분").
void FillLinear(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        const float x = static_cast<float>(pixel % WarpSide);
        const float y = static_cast<float>(pixel / WarpSide);
        for (uint32 slot = 0; slot < WarpOperands * WarpOperandFloats; ++slot) {
            const float scale = static_cast<float>(slot + 1);
            inputs.pixels[pixel][slot] =
                LinearX * scale * x + LinearY * scale * y + LinearBase * static_cast<float>(slot);
        }
    }
}

// 미분할 식이다: parameter 0은 피연산자 0, 1은 피연산자 0 + 피연산자 1(선형 식의 합)이다.
material::IrValueId BuildDerivative(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    material::IrValueId x = b.Operand(0, item.components);
    if (item.parameter == 1) {
        x = b.Take(b.Ir().Binary(IrOp::Add, x, b.Operand(1, item.components)));
    }

    return b.Pack(b.Take(b.Ir().Unary(item.op, x)));
}

constexpr float ExpSpecials[] = {0.0f, -0.0f, WarpInfinity, -WarpInfinity, 88.0f, -100.0f};
constexpr float LogSpecials[] = {0.0f, -0.0f, -1.0f, WarpInfinity, -WarpInfinity, 1.0f};
constexpr float RoundSpecials[] = {0.5f, 1.5f, 2.5f, -0.5f, -1.5f, -2.5f};
constexpr float ClassSpecials[] = {WarpInfinity, -WarpInfinity, WarpNaN, 0.0f, -0.0f, 1.0f};
constexpr float SaturateSpecials[] = {0.0f, 1.0f, -0.0f, 2.0f, -1.0f, 0.5f};
constexpr uint64 SingleOperand = 0;
constexpr uint64 SumOperands = 1;

const WarpCase UnaryCases[] = {
    // 정수다(Int·UInt).
    {.name = "BitwiseNot.int",
     .op = IrOp::BitwiseNot,
     .scalar = IrScalar::Int,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-IntegerLimit, IntegerLimit),
     .integral = true,
     .components = 2},
    {.name = "BitwiseNot.uint",
     .op = IrOp::BitwiseNot,
     .scalar = IrScalar::UInt,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.0f, IntegerLimit),
     .integral = true,
     .components = 2},
    {.name = "Negate.float", .op = IrOp::Negate, .build = BuildWarpUnary, .components = 4},
    {.name = "Negate.int",
     .op = IrOp::Negate,
     .scalar = IrScalar::Int,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-IntegerLimit, IntegerLimit),
     .integral = true,
     .components = 2},
    {.name = "Not.bool",
     .op = IrOp::Not,
     .scalar = IrScalar::Bool,
     .build = BuildWarpUnary,
     .components = 4},
    {.name = "Abs.float", .op = IrOp::Abs, .build = BuildWarpUnary, .components = 4},
    {.name = "Abs.int",
     .op = IrOp::Abs,
     .scalar = IrScalar::Int,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-IntegerLimit, IntegerLimit),
     .integral = true,
     .components = 2},
    {.name = "Sign.float",
     .op = IrOp::Sign,
     .build = BuildWarpUnary,
     .specials = Span<const float>(SaturateSpecials),
     .components = 4},
    {.name = "Sign.int",
     .op = IrOp::Sign,
     .scalar = IrScalar::Int,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-4.0f, 4.0f),
     .integral = true,
     .components = 2},
    // 초월·근사(묶음 (a)·(b)·(c) — 14.9.2절 "값의 뜻")다.
    {.name = "ACos",
     .op = IrOp::ACos,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-1.0f, 1.0f),
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "ACosFast",
     .op = IrOp::ACosFast,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-1.0f, 1.0f),
     .components = 4,
     .tolerance = WarpExpanded},
    {.name = "ACosh",
     .op = IrOp::ACosh,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(1.0f, 16.0f),
     .components = 4,
     .tolerance = WarpTranscendentalExpanded},
    {.name = "ASin",
     .op = IrOp::ASin,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-1.0f, 1.0f),
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "ASinFast",
     .op = IrOp::ASinFast,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-1.0f, 1.0f),
     .components = 4,
     .tolerance = WarpExpanded},
    {.name = "ASinh",
     .op = IrOp::ASinh,
     .build = BuildWarpUnary,
     .components = 4,
     .tolerance = WarpTranscendentalExpanded},
    {.name = "ATan",
     .op = IrOp::ATan,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-16.0f, 16.0f),
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "ATanFast",
     .op = IrOp::ATanFast,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-16.0f, 16.0f),
     .components = 4,
     .tolerance = WarpExpanded},
    {.name = "ATanh",
     .op = IrOp::ATanh,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-0.95f, 0.95f),
     .components = 4,
     .tolerance = WarpTranscendentalExpanded},
    {.name = "Ceil.float",
     .op = IrOp::Ceil,
     .build = BuildWarpUnary,
     .specials = Span<const float>(RoundSpecials),
     .components = 4},
    {.name = "Cos",
     .op = IrOp::Cos,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-WarpSinCosLimit, WarpSinCosLimit),
     .components = 4,
     .tolerance = WarpSinCos},
    {.name = "Cosh",
     .op = IrOp::Cosh,
     .build = BuildWarpUnary,
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "Exponential",
     .op = IrOp::Exponential,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-20.0f, 20.0f),
     .specials = Span<const float>(ExpSpecials),
     .components = 4,
     .tolerance = WarpTranscendentalExpanded},
    {.name = "Exponential2",
     .op = IrOp::Exponential2,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-20.0f, 20.0f),
     .specials = Span<const float>(ExpSpecials),
     .components = 4,
     .tolerance = WarpExp2},
    {.name = "Floor.float",
     .op = IrOp::Floor,
     .build = BuildWarpUnary,
     .specials = Span<const float>(RoundSpecials),
     .components = 4},
    {.name = "Frac.float",
     .op = IrOp::Frac,
     .build = BuildWarpUnary,
     .specials = Span<const float>(RoundSpecials),
     .components = 4},
    {.name = "IsFinite",
     .op = IrOp::IsFinite,
     .build = BuildWarpUnary,
     .specials = Span<const float>(ClassSpecials),
     .components = 4},
    {.name = "IsInf",
     .op = IrOp::IsInf,
     .build = BuildWarpUnary,
     .specials = Span<const float>(ClassSpecials),
     .components = 4},
    {.name = "IsNan",
     .op = IrOp::IsNan,
     .build = BuildWarpUnary,
     .specials = Span<const float>(ClassSpecials),
     .components = 4},
    {.name = "Length",
     .op = IrOp::Length,
     .build = BuildWarpUnary,
     .components = 3,
     .tolerance = WarpExpanded},
    {.name = "Logarithm",
     .op = IrOp::Logarithm,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.001f, 1000.0f),
     .specials = Span<const float>(LogSpecials),
     .components = 4,
     .tolerance = WarpTranscendentalExpanded},
    {.name = "Logarithm10",
     .op = IrOp::Logarithm10,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.001f, 1000.0f),
     .specials = Span<const float>(LogSpecials),
     .components = 4,
     .tolerance = WarpTranscendentalExpanded},
    {.name = "Logarithm2",
     .op = IrOp::Logarithm2,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.001f, 1000.0f),
     .specials = Span<const float>(LogSpecials),
     .components = 4,
     .tolerance = WarpLog2},
    {.name = "Reciprocal",
     .op = IrOp::Reciprocal,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.01f, 100.0f),
     .components = 4,
     .tolerance = WarpReciprocal},
    {.name = "Round.float",
     .op = IrOp::Round,
     .build = BuildWarpUnary,
     .specials = Span<const float>(RoundSpecials),
     .components = 4},
    {.name = "Rsqrt",
     .op = IrOp::Rsqrt,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.01f, 100.0f),
     .components = 4,
     .tolerance = WarpRsqrt},
    {.name = "Saturate.float",
     .op = IrOp::Saturate,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-2.0f, 2.0f),
     .specials = Span<const float>(SaturateSpecials),
     .components = 4},
    {.name = "Sin",
     .op = IrOp::Sin,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-WarpSinCosLimit, WarpSinCosLimit),
     .components = 4,
     .tolerance = WarpSinCos},
    {.name = "Sinh",
     .op = IrOp::Sinh,
     .build = BuildWarpUnary,
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "Sqrt",
     .op = IrOp::Sqrt,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(0.0f, 100.0f),
     .components = 4,
     .tolerance = WarpSqrt},
    {.name = "Tan",
     .op = IrOp::Tan,
     .build = BuildWarpUnary,
     IGNIS_WARP_FLOAT_RANGE(-1.5f, 1.5f),
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "Tanh",
     .op = IrOp::Tanh,
     .build = BuildWarpUnary,
     .components = 4,
     .tolerance = WarpDriverDefined},
    {.name = "Truncate.float",
     .op = IrOp::Truncate,
     .build = BuildWarpUnary,
     .specials = Span<const float>(RoundSpecials),
     .components = 4},
    {.name = "Normalize",
     .op = IrOp::Normalize,
     .build = BuildWarpUnary,
     .components = 3,
     .tolerance = WarpExpanded},
    // 미분: quad 안에서 선형인 식만(정확 — 이진 소수의 차분)이다.
    {.name = "Ddx",
     .op = IrOp::Ddx,
     .build = BuildDerivative,
     .components = 2,
     .fill = FillLinear,
     .parameter = SingleOperand},
    {.name = "Ddx.sum",
     .op = IrOp::Ddx,
     .build = BuildDerivative,
     .components = 4,
     .fill = FillLinear,
     .parameter = SumOperands},
    {.name = "Ddy",
     .op = IrOp::Ddy,
     .build = BuildDerivative,
     .components = 2,
     .fill = FillLinear,
     .parameter = SingleOperand},
    {.name = "Ddy.sum",
     .op = IrOp::Ddy,
     .build = BuildDerivative,
     .components = 4,
     .fill = FillLinear,
     .parameter = SumOperands},
};

} // namespace warp_unary_cases_file

Span<const WarpCase> WarpUnaryCases() noexcept {
    return warp_unary_cases_file::UnaryCases;
}

} // namespace rocks::bake_material_warp
