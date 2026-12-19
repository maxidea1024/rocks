#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"

#include <Platform/PlatformMath.h>

// 초월 함수다(Docs/Design/Ignis 14.9.2절 "값의 뜻"). 값은 DeterministicMath를 binary64로 계산해 한
// 번 반올림한다(IGD48). DXC가 기본 연산으로 펼치는 함수(pow·atan2)는 특수값만 전개식의 IEEE
// 결과를 따르고(아래 테이블), *Fast·역쌍곡 함수는 Rocks 셰이더 원문 함수(MaterialCommon.rsh)를
// 연산 순서 그대로 옮긴다.
namespace rocks::bake_material_transcendental {

namespace {

using bake_material::BakeMaterialEvalContext;
using bake_material::BakeMaterialSlot;
using bake_material::EvalAbs;
using bake_material::EvalLog;
using bake_material::EvalWiden;
using material::IrOp;
using material::IrValue;

// MathConstants.rsh Pi·HalfPi(float 상수 — 원문과 같은 반올림)다.
constexpr float Pi = 3.14159265358979323846f;
constexpr float HalfPi = 1.57079632679489661923f;

// MaterialCommon.rsh 계수다(UE FastMathThirdParty.ush).
constexpr float AcosFastSlope = -0.156583f;
constexpr float AtanFastC5 = 0.0872929f;
constexpr float AtanFastC3 = -0.301895f;

// pow 지수가 이 값의 리터럴(성분이 모두 같음)이면 DXC가 x * x로 바꾼다(TranslatePowImpl — p == 2만,
// FXC 호환 모드가 아님).
constexpr uint64 PowSquareExponentBits = 0x40000000u;

float Sqrt(float x) noexcept {
    return platform::PlatformMath::Sqrt(x);
}

// MaterialAcosFast(MaterialCommon.rsh:76–81).
float AcosFast(float input) noexcept {
    const float x = EvalAbs(input);
    float result = AcosFastSlope * x + HalfPi;
    result *= Sqrt(1.0f - x);
    return input >= 0.0f ? result : Pi - result;
}

// MaterialAsinFast(MaterialCommon.rsh:86–88).
float AsinFast(float x) noexcept {
    return HalfPi - AcosFast(x);
}

// MaterialAtanFastPositive(MaterialCommon.rsh:97–105).
float AtanFastPositive(float x) noexcept {
    const float t0 = x < 1.0f ? x : 1.0f / x;
    const float t1 = t0 * t0;
    float poly = AtanFastC5;
    poly = AtanFastC3 + poly * t1;
    poly = 1.0f + poly * t1;
    poly = poly * t0;
    return x < 1.0f ? poly : HalfPi - poly;
}

// MaterialAtanFast(MaterialCommon.rsh:107–110).
float AtanFast(float x) noexcept {
    const float t0 = AtanFastPositive(EvalAbs(x));
    return x < 0.0f ? -t0 : t0;
}

// MaterialAtan2Fast(MaterialCommon.rsh:115–127). max·min은 DXIL FMax·FMin 규칙이다.
float Atan2Fast(float y, float x) noexcept {
    float t0 = bake_material::EvalMax(EvalAbs(x), EvalAbs(y));
    const float t1 = bake_material::EvalMin(EvalAbs(x), EvalAbs(y));
    float t3 = t1 / t0;
    const float t4 = t3 * t3;
    t0 = AtanFastC5;
    t0 = t0 * t4 + AtanFastC3;
    t0 = t0 * t4 + 1.0f;
    t3 = t0 * t3;
    t3 = EvalAbs(y) > EvalAbs(x) ? HalfPi - t3 : t3;
    t3 = x < 0.0f ? Pi - t3 : t3;
    t3 = y < 0.0f ? -t3 : t3;
    return t3;
}

// MaterialAcosh(MaterialCommon.rsh:145–147).
float Acosh(float x) noexcept {
    return EvalLog(x + Sqrt((x - 1.0f) * (x + 1.0f)));
}

// MaterialAsinh(MaterialCommon.rsh — sign(x)은 int, 곱하기 전에 float가 된다).
float Asinh(float x) noexcept {
    const float magnitude = EvalAbs(x);
    return static_cast<float>(bake_material::EvalSignOf(x)) *
           EvalLog(magnitude + Sqrt(magnitude * magnitude + 1.0f));
}

// MaterialAtanh(MaterialCommon.rsh).
float Atanh(float x) noexcept {
    return 0.5f * EvalLog((1.0f + x) / (1.0f - x));
}

// atan2(y, x) 특수값 테이블(DXC TranslateAtan2 — atan(y / x) 뒤 사분면 고르기):
//   NaN 입력                     → NaN
//   x = ±0, y ≥ 0(±0 포함)        → π/2      (atan2(±0, ±0) = π/2)
//   x = ±0, y < 0                → −π/2
//   x = ±Inf, y = ±Inf           → NaN      (atan(NaN) + π)
//   y = ±0, x < 0                → +π       (−0도 +π — C99의 −π가 아니다)
//   그 밖                         → DeterministicMath Atan2
float Atan2(float y, float x) noexcept {
    constexpr float Infinity = __builtin_inff();
    constexpr float QuietNaN = __builtin_nanf("");
    if (y != y || x != x) {
        return y + x;
    }

    if (x == 0.0f) {
        return y >= 0.0f ? HalfPi : -HalfPi;
    }

    if ((x == Infinity || x == -Infinity) && (y == Infinity || y == -Infinity)) {
        return QuietNaN;
    }

    if (y == 0.0f && x < 0.0f) {
        return Pi;
    }

    return static_cast<float>(deterministic::Atan2(y, x));
}

// pow(x, y) 특수값 테이블(DXC TranslatePowImpl — exp2(y × log2(x))):
//   x 또는 y가 NaN, x < 0         → NaN      (log2(x < 0) = NaN, −0은 0으로 본다)
//   log2(x)가 ±Inf(x = 0·+Inf)    → y = 0이면 NaN(0 × Inf), 아니면 t = ±Inf
//   x = 1(log2 = 0)              → y = ±Inf면 NaN(Inf × 0), 아니면 1
//   y = ±Inf(그 밖의 x)           → t = ±Inf(부호는 y × log2(x))
//   t = +Inf → +Inf, t = −Inf → +0
//   그 밖                         → DeterministicMath Pow
float Pow(float x, float y) noexcept {
    constexpr float Infinity = __builtin_inff();
    constexpr float QuietNaN = __builtin_nanf("");
    if (x != x || y != y || x < 0.0f) {
        return QuietNaN;
    }

    const bool infiniteY = y == Infinity || y == -Infinity;
    float logSign = 0.0f;
    bool infiniteLog = false;
    if (x == 0.0f) {
        infiniteLog = true;
        logSign = -1.0f;
    } else if (x == Infinity) {
        infiniteLog = true;
        logSign = 1.0f;
    }

    if (infiniteLog) {
        if (y == 0.0f) {
            return QuietNaN;
        }

        return (y > 0.0f) == (logSign > 0.0f) ? Infinity : 0.0f;
    }

    if (x == 1.0f) {
        return infiniteY ? QuietNaN : 1.0f;
    }

    if (infiniteY) {
        return (y > 0.0f) == (x > 1.0f) ? Infinity : 0.0f;
    }

    return static_cast<float>(deterministic::Pow(x, y));
}

bool IsSquareExponent(const IrValue& exponent) noexcept {
    if (exponent.op != IrOp::Constant) {
        return false;
    }

    for (uint32 component = 0; component < exponent.type.components; ++component) {
        if (exponent.immediate[component] != PowSquareExponentBits) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace rocks::bake_material_transcendental

namespace rocks::bake_material {

Result<void> OpTranscendental(const BakeMaterialEvalContext& context,
                              const material::IrValue& value, BakeMaterialSlot out) noexcept {
    namespace transcendental = bake_material_transcendental;
    float (*function)(float) noexcept = nullptr;
    switch (value.op) {
    case material::IrOp::ACosFast:
        function = transcendental::AcosFast;
        break;
    case material::IrOp::ASinFast:
        function = transcendental::AsinFast;
        break;
    case material::IrOp::ATanFast:
        function = transcendental::AtanFast;
        break;
    case material::IrOp::ACosh:
        function = transcendental::Acosh;
        break;
    case material::IrOp::ASinh:
        function = transcendental::Asinh;
        break;
    case material::IrOp::ATanh:
        function = transcendental::Atanh;
        break;
    default:
        break;
    }

    if (function != nullptr) {
        EvalMapFloat1(context, value, out, function);
        return Result<void>::Success();
    }

    double (*widened)(double) noexcept = nullptr;
    switch (value.op) {
    case material::IrOp::ACos:
        widened = deterministic::Acos;
        break;
    case material::IrOp::ASin:
        widened = deterministic::Asin;
        break;
    case material::IrOp::ATan:
        widened = deterministic::Atan;
        break;
    case material::IrOp::Cos:
        widened = deterministic::Cos;
        break;
    case material::IrOp::Cosh:
        widened = deterministic::Cosh;
        break;
    case material::IrOp::Exponential:
        widened = deterministic::Exp;
        break;
    case material::IrOp::Exponential2:
        widened = deterministic::Exp2;
        break;
    case material::IrOp::Logarithm:
        widened = deterministic::Log;
        break;
    case material::IrOp::Logarithm10:
        widened = deterministic::Log10;
        break;
    case material::IrOp::Logarithm2:
        widened = deterministic::Log2;
        break;
    case material::IrOp::Sin:
        widened = deterministic::Sin;
        break;
    case material::IrOp::Sinh:
        widened = deterministic::Sinh;
        break;
    case material::IrOp::Tan:
        widened = deterministic::Tan;
        break;
    case material::IrOp::Tanh:
        widened = deterministic::Tanh;
        break;
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EvalMapFloat1(context, value, out,
                  [widened](float x) noexcept { return EvalWiden(widened, x); });
    return Result<void>::Success();
}

Result<void> OpTranscendental2(const BakeMaterialEvalContext& context,
                               const material::IrValue& value, BakeMaterialSlot out) noexcept {
    namespace transcendental = bake_material_transcendental;
    switch (value.op) {
    case material::IrOp::ATan2:
        EvalMapFloat2(context, value, out, transcendental::Atan2);
        return Result<void>::Success();
    case material::IrOp::ATan2Fast:
        EvalMapFloat2(context, value, out, transcendental::Atan2Fast);
        return Result<void>::Success();
    case material::IrOp::Pow:
        if (transcendental::IsSquareExponent(context.OperandValue(value, 1))) {
            EvalMapFloat2(context, value, out, [](float x, float) noexcept { return x * x; });
        } else {
            EvalMapFloat2(context, value, out, transcendental::Pow);
        }

        return Result<void>::Success();
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
}

} // namespace rocks::bake_material
