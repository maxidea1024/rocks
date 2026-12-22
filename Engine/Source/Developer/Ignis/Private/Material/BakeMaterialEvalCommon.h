#pragma once

#include "BakeMaterialEvalContext.h"

#include <Base/NumericLimits.h>
#include <DeterministicMath/DeterministicMath.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// 연산 평가 함수가 함께 쓰는 칸 읽기·쓰기와 성분 반복이다(Docs/Design/Ignis 14.9.2절). 칸 배치는
// BakeMaterialSlot이다.
namespace rocks::bake_material {

inline float EvalFloat(uint32 bits) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, &bits, sizeof(value));
    return value;
}

inline uint32 EvalBits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

// Double 성분 하나의 word 수다(tile·offset).
inline constexpr uint32 EvalDoubleWords = 2;

// 성분(행렬은 원소) 하나의 word 수다.
inline uint32 EvalComponentWidth(material::IrType type) noexcept {
    return type.scalar == material::IrScalar::Double ? EvalDoubleWords : 1;
}

// 성분(행렬은 원소) 수다.
inline uint32 EvalElements(material::IrType type) noexcept {
    return static_cast<uint32>(type.components) * type.rows;
}

// 칸 하나의 word 수다. 텍스처는 텍스처 표 번호 한 word, 표면·속성 집합·aggregate는 0이다(계약
// 위반 — 모듈에 남지 않는다).
inline uint32 EvalWidth(material::IrType type) noexcept {
    if (type.IsTexture()) {
        return 1;
    }

    if (type.IsOpaque()) {
        return 0;
    }

    return EvalElements(type) * EvalComponentWidth(type);
}

// float를 binary64로 넓혀 DeterministicMath로 계산하고 한 번 반올림한다(결정 IGD48).
template <typename Function>
float EvalWiden(Function function, float x) noexcept {
    return static_cast<float>(function(static_cast<double>(x)));
}

// 단항 성분 함수를 칸마다 적용한다. function(uint32 word) → uint32 word이고 성분 수는 피연산자
// 형에서 온다(Bool 결과도 같은 성분 수).
template <typename Function>
void EvalMap1(const BakeMaterialEvalContext& context, const material::IrValue& value,
              BakeMaterialSlot out, Function function) noexcept {
    const BakeMaterialSlot& a = context.Operand(value, 0);
    const uint32 elements = EvalElements(context.OperandValue(value, 0).type);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* x = a.Lane(lane);
        uint32* result = out.Lane(lane);
        for (uint32 element = 0; element < elements; ++element) {
            result[element] = function(x[element]);
        }
    }
}

// 이항 성분 함수다(두 피연산자는 같은 형 — IrBuilder 형 규칙).
template <typename Function>
void EvalMap2(const BakeMaterialEvalContext& context, const material::IrValue& value,
              BakeMaterialSlot out, Function function) noexcept {
    const BakeMaterialSlot& a = context.Operand(value, 0);
    const BakeMaterialSlot& b = context.Operand(value, 1);
    const uint32 elements = EvalElements(context.OperandValue(value, 0).type);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* x = a.Lane(lane);
        const uint32* y = b.Lane(lane);
        uint32* result = out.Lane(lane);
        for (uint32 element = 0; element < elements; ++element) {
            result[element] = function(x[element], y[element]);
        }
    }
}

// 삼항 성분 함수다(세 피연산자는 같은 형).
template <typename Function>
void EvalMap3(const BakeMaterialEvalContext& context, const material::IrValue& value,
              BakeMaterialSlot out, Function function) noexcept {
    const BakeMaterialSlot& a = context.Operand(value, 0);
    const BakeMaterialSlot& b = context.Operand(value, 1);
    const BakeMaterialSlot& c = context.Operand(value, 2);
    const uint32 elements = EvalElements(context.OperandValue(value, 0).type);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* x = a.Lane(lane);
        const uint32* y = b.Lane(lane);
        const uint32* z = c.Lane(lane);
        uint32* result = out.Lane(lane);
        for (uint32 element = 0; element < elements; ++element) {
            result[element] = function(x[element], y[element], z[element]);
        }
    }
}

// float 단항 성분 함수다(function(float) → float).
template <typename Function>
void EvalMapFloat1(const BakeMaterialEvalContext& context, const material::IrValue& value,
                   BakeMaterialSlot out, Function function) noexcept {
    EvalMap1(context, value, out,
             [&function](uint32 x) noexcept { return EvalBits(function(EvalFloat(x))); });
}

// float 이항 성분 함수다(function(float, float) → float).
template <typename Function>
void EvalMapFloat2(const BakeMaterialEvalContext& context, const material::IrValue& value,
                   BakeMaterialSlot out, Function function) noexcept {
    EvalMap2(context, value, out, [&function](uint32 x, uint32 y) noexcept {
        return EvalBits(function(EvalFloat(x), EvalFloat(y)));
    });
}

// float 삼항 성분 함수다.
template <typename Function>
void EvalMapFloat3(const BakeMaterialEvalContext& context, const material::IrValue& value,
                   BakeMaterialSlot out, Function function) noexcept {
    EvalMap3(context, value, out, [&function](uint32 x, uint32 y, uint32 z) noexcept {
        return EvalBits(function(EvalFloat(x), EvalFloat(y), EvalFloat(z)));
    });
}

// HLSL floor·ceil·round·trunc(DXIL Round_ni·Round_pi·Round_ne·Round_z — 정확한 연산)다.
inline float EvalFloor(float x) noexcept {
    return static_cast<float>(deterministic::Floor(x));
}

inline float EvalCeil(float x) noexcept {
    return static_cast<float>(-deterministic::Floor(-static_cast<double>(x)));
}

inline float EvalRound(float x) noexcept {
    return static_cast<float>(deterministic::RoundHalfEven(x));
}

inline float EvalTrunc(float x) noexcept {
    return static_cast<float>(deterministic::Trunc(x));
}

// HLSL frac(DXIL Frc — x − floor(x)).
inline float EvalFrac(float x) noexcept {
    return x - EvalFloor(x);
}

// HLSL saturate(DXIL Saturate — NaN은 0, D3D 규칙).
inline float EvalSaturate(float x) noexcept {
    return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f;
}

// HLSL abs(float — DXIL FAbs, 부호 bit만 지운다).
inline float EvalAbs(float x) noexcept {
    constexpr uint32 MagnitudeMask = static_cast<uint32>(NumericLimits<int32>::Max());
    return EvalFloat(EvalBits(x) & MagnitudeMask);
}

// HLSL max·min(float — DXIL FMax·FMin, D3D 규칙: 한쪽이 NaN이면 다른 쪽).
inline float EvalMax(float a, float b) noexcept {
    if (a != a) {
        return b;
    }

    if (b != b) {
        return a;
    }

    return a >= b ? a : b;
}

inline float EvalMin(float a, float b) noexcept {
    if (a != a) {
        return b;
    }

    if (b != b) {
        return a;
    }

    return a <= b ? a : b;
}

// HLSL sign(float)의 정수 값이다(DXC — (0 < x) − (x < 0), NaN은 0).
inline int32 EvalSignOf(float x) noexcept {
    return static_cast<int32>(0.0f < x) - static_cast<int32>(x < 0.0f);
}

// float log·log2(DeterministicMath — 특수값은 IEEE 전개식과 같다: 0 → −Inf, 음수 → NaN).
inline float EvalLog(float x) noexcept {
    return EvalWiden(deterministic::Log, x);
}

// 1/sqrt(x)를 binary64로 계산해 한 번 반올림한다(DXIL Rsqrt — IGD48). +0은 +Inf, −0은 −Inf다.
inline float EvalRsqrt(float x) noexcept {
    return static_cast<float>(1.0 / platform::PlatformMath::Sqrt(static_cast<double>(x)));
}

// HLSL lerp(DXC TranslateLerp — x + s × (y − x)).
inline float EvalLerp(float x, float y, float s) noexcept {
    return x + s * (y - x);
}

// float 성분 하나를 정수로 바꾼다(14.9.2절 "정의되지 않은 경우의 고정값": NaN은 0, 범위 밖은 그
// 형의 최소·최대, 안쪽은 0 쪽으로 자른다 — HLSL).
inline uint32 EvalFloatToInteger(float value, bool isSigned) noexcept {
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

} // namespace rocks::bake_material
