// Plume 계산 연산의 GPU 정의다(Docs/Design/Plume/07-PlumeVm.ko.md 7.12·7.13절, 08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md 8.26.4절). HLSL 백엔드가 낸 kernel이 IR 계산 명령마다 PlumeOp_<VM 연산
// 이름>을 한 번 부른다. 값은 VM lane처럼 모두 32 bit uint다(float·int는 bit 그대로, bool은 mask —
// 참 0xFFFFFFFF, 거짓 0). 식은 CPU 핵(Engine/Source/Runtime/PlumeVm/Private/PlumeVmKernelBody.h)과 같은
// 순서의 같은 기본 연산이고 계수는 같은 bit다. float 중간값은 precise라 융합(FMA)이 없다.
//
// CPU와 다른 점(PUD479): NaN 결과의 bit(장치가 정함)와 비정규 수(장치가 0으로 버릴 수 있음). 그 밖의
// 차이는 결함이다.
//
// 사용 예(백엔드가 낸 원문):
//   const uint v3 = PlumeOp_add(v1, v2);
//   const uint v4 = PlumeOp_select(PlumeOp_cmplt(v3, v0), v3, v0);
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"

// ---- 상수(CPU 핵과 같은 bit) ----

static const uint PlumeSignMask = 0x80000000u;
static const uint PlumeAllOnes = 0xFFFFFFFFu;
static const uint PlumePositiveInfinityBits = 0x7F800000u;
static const uint PlumeQuietNaNBits = 0x7FC00000u;
static const uint PlumeHashMultiplier1 = 0x7FEB352Du;
static const uint PlumeHashMultiplier2 = 0x846CA68Bu;
static const float PlumeOne = 1.0;
// UE VectorVM Epsilon(div·rcp·rsq·sqrt·pow·fmod 보호)이다.
static const float PlumeGuardEpsilon = asfloat(0x322BCC77u);
static const float PlumeTwoPow23 = asfloat(0x4B000000u);
static const float PlumeTwoPow31 = asfloat(0x4F000000u);
static const float PlumeMinNormal = asfloat(0x00800000u);
static const float PlumeTwoPow25 = asfloat(0x4C000000u);
static const float PlumePi = asfloat(0x40490FDBu);
static const float PlumeHalfPi = asfloat(0x3FC90FDBu);
static const float PlumeQuarterPi = asfloat(0x3F490FDBu);
static const float PlumeFourOverPi = asfloat(0x3FA2F983u);
// π/4의 Cody-Waite 다섯 조각이다(7.13절).
static const float PlumeQuarterPiPart1 = asfloat(0x3F490000u);
static const float PlumeQuarterPiPart2 = asfloat(0x397DC000u);
static const float PlumeQuarterPiPart3 = asfloat(0xB3AF0000u);
static const float PlumeQuarterPiPart4 = asfloat(0x2E05C000u);
static const float PlumeQuarterPiPart5 = asfloat(0xA8E7B967u);
static const float PlumeTrigReductionLimit = asfloat(0x4E6E6B28u);
static const float PlumePiLow = asfloat(0xB3BBBD2Eu);
static const float PlumeHalfPiLow = asfloat(0xB33BBD2Eu);
static const float PlumeQuarterPiLow = asfloat(0xB2BBBD2Eu);
static const float PlumeLog2E = asfloat(0x3FB8AA3Bu);
static const float PlumeLn2Part1 = asfloat(0x3F318000u);
static const float PlumeLn2Part2 = asfloat(0xB95E8083u);
static const float PlumeLog2EMinusOne = asfloat(0x3EE2A8EDu);
static const float PlumeSqrtHalf = asfloat(0x3F3504F3u);
static const float PlumeTanPi8 = asfloat(0x3ED413CDu);
static const float PlumeTan3Pi8 = asfloat(0x401A827Au);
static const float PlumeRandomScale = asfloat(0x33800000u);
static const float PlumeNoise1Scale = asfloat(0x3ECA3D71u);
static const float PlumeNoise2Skew = asfloat(0x3EBB67AEu);
static const float PlumeNoise2Unskew = asfloat(0x3E58658Cu);
static const float PlumeNoise2UnskewTwice = asfloat(0x3ED8658Cu);
static const float PlumeNoise2Radius = asfloat(0x3F000000u);
static const float PlumeNoise2Scale = asfloat(0x428C0000u);
static const float PlumeNoise3Skew = asfloat(0x3EAAAAABu);
static const float PlumeNoise3Unskew = asfloat(0x3E2AAAABu);
static const float PlumeNoise3UnskewTwice = asfloat(0x3EAAAAABu);
static const float PlumeNoise3UnskewThrice = asfloat(0x3F000000u);
static const float PlumeNoise3Radius = asfloat(0x3F19999Au);
static const float PlumeNoise3Scale = asfloat(0x42000000u);

// ---- 공통 기본 연산 ----

// 비교 결과 mask다.
uint PlumeMask(bool value) {
    return value ? PlumeAllOnes : 0u;
}

uint PlumeSelectBits(uint mask, uint a, uint b) {
    return (mask & a) | (~mask & b);
}

float PlumeSelectF(uint mask, float a, float b) {
    return asfloat(PlumeSelectBits(mask, asuint(a), asuint(b)));
}

float PlumeMaskF(uint mask, float a) {
    return asfloat(mask & asuint(a));
}

uint PlumeSignOf(float a) {
    return asuint(a) & PlumeSignMask;
}

float PlumeXorSign(float a, uint sign) {
    return asfloat(asuint(a) ^ sign);
}

float PlumeAbsF(float a) {
    return asfloat(asuint(a) & ~PlumeSignMask);
}

float PlumeNegF(float a) {
    return asfloat(asuint(a) ^ PlumeSignMask);
}

// NaN 판정을 bit로 한다(컴파일러가 a != a를 NaN 없음 가정으로 지우지 못하게).
uint PlumeIsNaN(float a) {
    return PlumeMask((asuint(a) & ~PlumeSignMask) > PlumePositiveInfinityBits);
}

float PlumeInfinity() {
    return asfloat(PlumePositiveInfinityBits);
}

float PlumeNaN() {
    return asfloat(PlumeQuietNaNBits);
}

// a < b ? a : b(NaN이면 b) — CPU 핵 MinF.
float PlumeMinF(float a, float b) {
    return PlumeSelectF(PlumeMask(a < b), a, b);
}

// a > b ? a : b(NaN이면 b).
float PlumeMaxF(float a, float b) {
    return PlumeSelectF(PlumeMask(b < a), a, b);
}

int PlumeMinI(int a, int b) {
    return a < b ? a : b;
}

int PlumeMaxI(int a, int b) {
    return b < a ? a : b;
}

// 2의 보수 감싸기 덧셈·뺄셈·곱셈이다(uint로 계산해 부호 있는 넘침을 피함).
int PlumeAddWrap(int a, int b) {
    return asint(asuint(a) + asuint(b));
}

int PlumeSubWrap(int a, int b) {
    return asint(asuint(a) - asuint(b));
}

int PlumeMulWrap(int a, int b) {
    return asint(asuint(a) * asuint(b));
}

// ---- 반올림(IEEE, −0 보존) ----

float PlumeTruncF(float a) {
    const uint small = PlumeMask(PlumeAbsF(a) < PlumeTwoPow23);
    const float safe = PlumeMaskF(small, a);
    const float truncated = asfloat(asuint((float)(int)safe) | PlumeSignOf(a));
    return PlumeSelectF(small, truncated, a);
}

float PlumeFloorF(float a) {
    const float truncated = PlumeTruncF(a);
    precise const float lowered = truncated - PlumeOne;
    return PlumeSelectF(PlumeMask(a < truncated), lowered, truncated);
}

float PlumeCeilF(float a) {
    const float truncated = PlumeTruncF(a);
    precise const float raised = truncated + PlumeOne;
    return PlumeSelectF(PlumeMask(truncated < a), raised, truncated);
}

// 가장 가까운 정수, 반은 짝수다(2^23을 더하고 빼면 기본 반올림이 정수 자리에서 일어난다).
float PlumeRoundF(float a) {
    const float magnitude = PlumeAbsF(a);
    const uint small = PlumeMask(magnitude < PlumeTwoPow23);
    precise const float shifted = magnitude + PlumeTwoPow23;
    precise const float rounded = shifted - PlumeTwoPow23;
    return PlumeSelectF(small, asfloat(asuint(rounded) | PlumeSignOf(a)), a);
}

// 0 쪽 버림, NaN → 0, 범위 밖은 포화(D3D 변환 규칙 — 범위 밖 변환은 HLSL에서 정해지지 않아 막음).
int PlumeFloatToInt(float a) {
    const uint inRange = PlumeMask(PlumeAbsF(a) < PlumeTwoPow31);
    int result = asint(inRange & asuint((int)PlumeMaskF(inRange, a)));
    result = PlumeTwoPow31 <= a ? 0x7FFFFFFF : result;
    return a <= -PlumeTwoPow31 ? asint(PlumeSignMask) : result;
}

// ---- 보호된 나눗셈·제곱근(UE VectorVM Epsilon) ----

float PlumeGuardedDiv(float a, float b) {
    const uint guard = PlumeMask(PlumeGuardEpsilon < PlumeAbsF(b));
    precise const float quotient = a / PlumeSelectF(guard, b, PlumeOne);
    return PlumeMaskF(guard, quotient);
}

float PlumeGuardedSqrt(float a) {
    const uint guard = PlumeMask(PlumeGuardEpsilon < a);
    precise const float root = sqrt(PlumeSelectF(guard, a, PlumeOne));
    return PlumeMaskF(guard, root);
}

float PlumeGuardedRsq(float a) {
    const uint guard = PlumeMask(PlumeGuardEpsilon < a);
    precise const float root = sqrt(PlumeSelectF(guard, a, PlumeOne));
    precise const float inverse = PlumeOne / root;
    return PlumeMaskF(guard, inverse);
}

float PlumeFmodF(float a, float b) {
    const uint guard = PlumeMask(PlumeGuardEpsilon < PlumeAbsF(b));
    const float divisor = PlumeSelectF(guard, b, PlumeOne);
    precise const float ratio = a / divisor;
    const float quotient = PlumeTruncF(ratio);
    precise const float product = divisor * quotient;
    precise const float remainder = a - product;
    return PlumeMaskF(guard, remainder);
}

// x · 2^n이다. n은 −151–129이고 두 번 곱해 비정규 결과도 한 번만 반올림한다.
float PlumeScaleByPowerOfTwo(float x, int n) {
    const int first = n >> 1;
    const int second = n - first;
    const float scale1 = asfloat(uint(first + 127) << 23);
    const float scale2 = asfloat(uint(second + 127) << 23);
    precise const float once = x * scale1;
    precise const float twice = once * scale2;
    return twice;
}

// ---- 삼각 함수(Cephes sinf·cosf·tanf) ----

// |a|를 π/4 배수 j(짝수로 올림)와 나머지 x로 나눈다.
void PlumeReduceQuarterPi(float magnitude, out float remainder, out int octant) {
    const float clamped = PlumeMinF(magnitude, PlumeTrigReductionLimit);
    precise const float scaled = clamped * PlumeFourOverPi;
    int j = (int)scaled;
    j = j + (j & 1);
    const float y = (float)j;
    precise float x = magnitude - y * PlumeQuarterPiPart1;
    x = x - y * PlumeQuarterPiPart2;
    x = x - y * PlumeQuarterPiPart3;
    x = x - y * PlumeQuarterPiPart4;
    x = x - y * PlumeQuarterPiPart5;
    remainder = x;
    octant = j;
}

float PlumeSinPolynomial(float x, float z) {
    precise float poly = asfloat(0xB94CA1F9u) * z + asfloat(0x3C08839Eu);
    poly = poly * z - asfloat(0x3E2AAAA3u);
    precise const float result = poly * z * x + x;
    return result;
}

float PlumeCosPolynomial(float z) {
    precise float poly = asfloat(0x37CCF5CEu) * z - asfloat(0x3AB6061Au);
    poly = poly * z + asfloat(0x3D2AAAA5u);
    precise float y = poly * z * z;
    y = y - 0.5 * z;
    y = y + PlumeOne;
    return y;
}

// 유한하지 않은 입력(±∞·NaN)은 NaN이다.
float PlumeFiniteOrNaN(float magnitude, float value) {
    return PlumeSelectF(PlumeMask(magnitude < PlumeInfinity()), value, PlumeNaN());
}

float PlumeSinF(float a) {
    const float magnitude = PlumeAbsF(a);
    float x;
    int j;
    PlumeReduceQuarterPi(magnitude, x, j);
    const uint sign = PlumeSignOf(a) ^ (uint(j & 4) << 29);
    precise const float z = x * x;
    const uint usesCos = PlumeMask(((j + 1) & 2) == 2);
    const float y = PlumeSelectF(usesCos, PlumeCosPolynomial(z), PlumeSinPolynomial(x, z));
    return PlumeFiniteOrNaN(magnitude, PlumeXorSign(y, sign));
}

float PlumeCosF(float a) {
    const float magnitude = PlumeAbsF(a);
    float x;
    int j;
    PlumeReduceQuarterPi(magnitude, x, j);
    const uint sign = (uint(j & 4) << 29) ^ (uint(j & 2) << 30);
    precise const float z = x * x;
    const uint usesSin = PlumeMask(((j + 1) & 2) == 2);
    const float y = PlumeSelectF(usesSin, PlumeSinPolynomial(x, z), PlumeCosPolynomial(z));
    return PlumeFiniteOrNaN(magnitude, PlumeXorSign(y, sign));
}

float PlumeTanF(float a) {
    const float magnitude = PlumeAbsF(a);
    float x;
    int j;
    PlumeReduceQuarterPi(magnitude, x, j);
    precise const float zz = x * x;
    precise float poly = asfloat(0x3C19C53Bu) * zz + asfloat(0x3B4C779Cu);
    poly = poly * zz + asfloat(0x3CC821B5u);
    poly = poly * zz + asfloat(0x3D5AC5C9u);
    poly = poly * zz + asfloat(0x3E0896DDu);
    poly = poly * zz + asfloat(0x3EAAAA6Fu);
    precise float y = poly * zz * x + x;
    // 홀수 사분면은 −1/y다. y = ±0이면 ∓∞(0 나누기를 피해 직접 만든다).
    const uint zero = PlumeMask(y == 0.0);
    precise const float inverse = -PlumeOne / PlumeSelectF(zero, PlumeOne, y);
    const float reciprocal =
        PlumeSelectF(zero, PlumeXorSign(PlumeNegF(PlumeInfinity()), PlumeSignOf(y)), inverse);
    y = PlumeSelectF(PlumeMask((j & 2) == 2), reciprocal, y);
    return PlumeFiniteOrNaN(magnitude, PlumeXorSign(y, PlumeSignOf(a)));
}

// ---- 지수·로그(Cephes expf·exp2f·logf·log2f) ----

float PlumeExpF(float a) {
    const float clamped = PlumeMaxF(PlumeMinF(a, asfloat(0x42B20000u)), asfloat(0xC2D00000u));
    precise const float scaled = PlumeLog2E * clamped + 0.5;
    const float z = PlumeFloorF(scaled);
    precise float x = clamped - z * PlumeLn2Part1;
    x = x - z * PlumeLn2Part2;
    precise const float xx = x * x;
    precise float poly = asfloat(0x39506967u) * x + asfloat(0x3AB743CEu);
    poly = poly * x + asfloat(0x3C088908u);
    poly = poly * x + asfloat(0x3D2AA9C1u);
    poly = poly * x + asfloat(0x3E2AAAAAu);
    poly = poly * x + asfloat(0x3F000000u);
    precise const float y = poly * xx + x + PlumeOne;
    const float result = PlumeScaleByPowerOfTwo(y, (int)z);
    return PlumeSelectF(PlumeIsNaN(a), a, result);
}

float PlumeExp2F(float a) {
    const float clamped = PlumeMaxF(PlumeMinF(a, asfloat(0x43010000u)), asfloat(0xC3170000u));
    float whole = PlumeFloorF(clamped);
    precise float x = clamped - whole;
    const uint up = PlumeMask(0.5 < x);
    precise const float raisedWhole = whole + PlumeMaskF(up, PlumeOne);
    whole = raisedWhole;
    x = x - PlumeMaskF(up, PlumeOne);
    precise float poly = asfloat(0x3920FDDEu) * x + asfloat(0x3AAF9F29u);
    poly = poly * x + asfloat(0x3C1D96A6u);
    poly = poly * x + asfloat(0x3D635774u);
    poly = poly * x + asfloat(0x3E75FDEEu);
    poly = poly * x + asfloat(0x3F317218u);
    precise const float y = poly * x + PlumeOne;
    const float result = PlumeScaleByPowerOfTwo(y, (int)whole);
    return PlumeSelectF(PlumeIsNaN(a), a, result);
}

// 양의 유한 x를 m ∈ [√½, √2) − 1과 지수 e로 나눈다(Cephes frexp 뒤 보정).
void PlumeSplitLog(float positive, out float m, out int e) {
    const uint subnormal = PlumeMask(positive < PlumeMinNormal);
    precise const float enlarged = positive * PlumeTwoPow25;
    const float scaled = PlumeSelectF(subnormal, enlarged, positive);
    const uint bits = asuint(scaled);
    e = (int)(bits >> 23) - 126 - asint(subnormal & 25u);
    const float mantissa = asfloat((bits & 0x007FFFFFu) | 0x3F000000u);
    const uint low = PlumeMask(mantissa < PlumeSqrtHalf);
    e = e + asint(low); // low는 −1 mask다
    precise const float doubled = mantissa + mantissa - PlumeOne;
    precise const float single = mantissa - PlumeOne;
    m = PlumeSelectF(low, doubled, single);
}

float PlumeLogPolynomial(float x, float z) {
    precise float poly = asfloat(0x3D9021BBu) * x - asfloat(0x3DEBD1B8u);
    poly = poly * x + asfloat(0x3DEF251Au);
    poly = poly * x - asfloat(0x3DFE5D4Fu);
    poly = poly * x + asfloat(0x3E11E9BFu);
    poly = poly * x - asfloat(0x3E2AAE50u);
    poly = poly * x + asfloat(0x3E4CCEACu);
    poly = poly * x - asfloat(0x3E7FFFFCu);
    poly = poly * x + asfloat(0x3EAAAAAAu);
    precise const float result = poly * x * z;
    return result;
}

// a > 0 ? ln a : 0(UE VectorVM 보호 — 0·음수·NaN은 0).
float PlumeLogF(float a) {
    const uint guard = PlumeMask(0.0 < a);
    float x;
    int e;
    PlumeSplitLog(PlumeSelectF(guard, a, PlumeOne), x, e);
    const float fe = (float)e;
    precise const float z = x * x;
    precise float y = PlumeLogPolynomial(x, z);
    y = y + PlumeLn2Part2 * fe;
    y = y + -0.5 * z;
    precise float result = x + y;
    result = result + PlumeLn2Part1 * fe;
    const float finite = PlumeSelectF(PlumeMask(a == PlumeInfinity()), a, result);
    return PlumeMaskF(guard, finite);
}

// IEEE 특수값: ±0 → −∞, 음수 → NaN, NaN → NaN, +∞ → +∞.
float PlumeLog2F(float a) {
    const uint positive = PlumeMask(0.0 < a);
    float x;
    int e;
    PlumeSplitLog(PlumeSelectF(positive, a, PlumeOne), x, e);
    precise const float z = x * x;
    precise float y = PlumeLogPolynomial(x, z);
    y = y + -0.5 * z;
    precise float result = y * PlumeLog2EMinusOne;
    result = result + x * PlumeLog2EMinusOne;
    result = result + y;
    result = result + x;
    result = result + (float)e;
    float special = PlumeSelectF(PlumeMask(a == PlumeInfinity()), a, result);
    special = PlumeSelectF(PlumeMask(a == 0.0), PlumeNegF(PlumeInfinity()), special);
    special = PlumeSelectF(PlumeMask(a < 0.0), PlumeNaN(), special);
    return PlumeSelectF(PlumeIsNaN(a), a, special);
}

// a > 1e-8 ? 2^(b · log2 a) : 0.
float PlumePowF(float a, float b) {
    const uint guard = PlumeMask(PlumeGuardEpsilon < a);
    precise const float exponent = b * PlumeLog2F(PlumeSelectF(guard, a, PlumeOne));
    return PlumeMaskF(guard, PlumeExp2F(exponent));
}

// ---- 역삼각 함수(Cephes atanf, C99 부록 F atan2) ----

// x ≥ 0(또는 NaN)의 atan이다.
float PlumeAtanNonNegative(float x) {
    const uint large = PlumeMask(PlumeTan3Pi8 < x);
    const uint middle = ~large & PlumeMask(PlumeTanPi8 < x);
    precise const float largeX = -(PlumeOne / PlumeSelectF(large, x, PlumeOne));
    precise const float middleX = (x - PlumeOne) / (x + PlumeOne);
    const float reduced = PlumeSelectF(large, largeX, PlumeSelectF(middle, middleX, x));
    const float base = PlumeSelectF(large, PlumeHalfPi, PlumeMaskF(middle, PlumeQuarterPi));
    const float baseLow = PlumeSelectF(large, PlumeHalfPiLow, PlumeMaskF(middle, PlumeQuarterPiLow));
    precise const float z = reduced * reduced;
    precise float poly = asfloat(0x3DA4F0D1u) * z - asfloat(0x3E0E1B85u);
    poly = poly * z + asfloat(0x3E4C925Fu);
    poly = poly * z - asfloat(0x3EAAAA2Au);
    // 작은 항부터 더한다: 다항식 꼬리 + 기준 각의 낮은 조각, 그 뒤 축소 값, 마지막에 기준 각.
    precise const float tail = poly * z * reduced + baseLow;
    precise const float result = base + (tail + reduced);
    return result;
}

float PlumeAtanF(float a) {
    return PlumeXorSign(PlumeAtanNonNegative(PlumeAbsF(a)), PlumeSignOf(a));
}

// 점 (x = b, y = a)의 편각이다.
float PlumeAtan2F(float a, float b) {
    const float ax = PlumeAbsF(b);
    const float ay = PlumeAbsF(a);
    const uint xZero = PlumeMask(ax == 0.0);
    precise const float ratio = ay / PlumeSelectF(xZero, PlumeOne, ax);
    float base = PlumeAtanNonNegative(ratio);
    // 상수 각(π/2·π/4)은 float 반올림 차(baseLow)를 따로 둔다. 다항식 결과의 차는 알 수 없어 0이다.
    const uint yNonZero = ~PlumeMask(ay == 0.0);
    base = PlumeSelectF(xZero, PlumeHalfPi, base);
    float baseLow = PlumeMaskF(xZero & yNonZero, PlumeHalfPiLow);
    base = PlumeMaskF(yNonZero, base);
    const uint bothInfinite = PlumeMask(ax == PlumeInfinity()) & PlumeMask(ay == PlumeInfinity());
    base = PlumeSelectF(bothInfinite, PlumeQuarterPi, base);
    baseLow = PlumeSelectF(bothInfinite, PlumeQuarterPiLow, baseLow);
    const uint xNegative = asuint(asint(asuint(b)) >> 31);
    // x < 0이면 π − base다. base ≥ π/2이면 뺄셈이 정확해 (π − base) + (πlow − baseLow)가 반올림 한
    // 번이다.
    precise const float reflected = (PlumePi - base) + (PlumePiLow - baseLow);
    float result = PlumeSelectF(xNegative, reflected, base);
    result = PlumeXorSign(result, PlumeSignOf(a));
    precise const float nanSum = a + b;
    return PlumeSelectF(PlumeIsNaN(a) | PlumeIsNaN(b), nanSum, result);
}

float PlumeAcosSide(float a) {
    precise const float product = (PlumeOne - a) * (PlumeOne + a);
    return PlumeGuardedSqrt(product);
}

// ---- 해시·난수(7.13절) ----

uint PlumeHash(uint x) {
    x = x ^ (x >> 16);
    x = x * PlumeHashMultiplier1;
    x = x ^ (x >> 15);
    x = x * PlumeHashMultiplier2;
    return x ^ (x >> 16);
}

// Rand01(seed, r, site) — seedHash는 H(seed)다.
float PlumeRandom01(uint seedHash, uint row, uint site) {
    const uint hash = PlumeHash(PlumeHash(seedHash ^ row) ^ site);
    precise const float result = (float)(int)(hash >> 8) * PlumeRandomScale;
    return result;
}

// ---- simplex noise(Gustavson, 격자 기울기는 해시로 고른다) ----

uint PlumeLatticeHash2(int i, int j) {
    return PlumeHash(PlumeHash(asuint(i)) ^ asuint(j));
}

uint PlumeLatticeHash3(int i, int j, int k) {
    return PlumeHash(PlumeHash(PlumeHash(asuint(i)) ^ asuint(j)) ^ asuint(k));
}

// 1D 기울기: 크기 1 + (h & 7), bit 3이 부호.
float PlumeGradient1(uint hash, float x) {
    const float magnitude = (float)(int)((hash & 7u) + 1u);
    precise const float result = PlumeXorSign(magnitude, (hash & 8u) << 28) * x;
    return result;
}

// 2D 기울기 8방향: (1,1) (−1,1) (1,−1) (−1,−1) (1,0) (−1,0) (0,1) (0,−1).
float PlumeGradient2(uint hash, float x, float y) {
    const uint xSign = (hash & 1u) << 31;
    const uint bit2 = PlumeMask((hash & 2u) == 2u);
    precise const float diagonal = PlumeXorSign(x, xSign) + PlumeXorSign(y, (hash & 2u) << 30);
    const float axis = PlumeXorSign(PlumeSelectF(bit2, y, x), xSign);
    return PlumeSelectF(PlumeMask((hash & 4u) == 4u), axis, diagonal);
}

// 3D 기울기 12 모서리(Perlin의 16 경우 대응).
float PlumeGradient3(uint hash, float x, float y, float z) {
    const uint h = hash & 15u;
    const uint below8 = PlumeMask(h < 8u);
    const uint below4 = PlumeMask(h < 4u);
    const uint twelveOrFourteen = PlumeMask((h & 13u) == 12u);
    const float u = PlumeSelectF(below8, x, y);
    const float v = PlumeSelectF(below4, y, PlumeSelectF(twelveOrFourteen, x, z));
    precise const float result = PlumeXorSign(u, (h & 1u) << 31) + PlumeXorSign(v, (h & 2u) << 30);
    return result;
}

float PlumeClampUnit(float value) {
    return PlumeMinF(PlumeMaxF(value, -PlumeOne), PlumeOne);
}

// t⁴ · gradient(t < 0이면 0)이다.
float PlumeCorner(float t, float gradient) {
    precise const float squared = t * t;
    precise const float value = squared * squared * gradient;
    return PlumeMaskF(~PlumeMask(t < 0.0), value);
}

float PlumeNoise1F(float x) {
    const float cell = PlumeFloorF(x);
    const int i0 = PlumeFloatToInt(cell);
    precise const float x0 = x - cell;
    precise const float x1 = x0 - PlumeOne;
    precise float t0 = PlumeOne - x0 * x0;
    t0 = t0 * t0;
    precise const float n0 = t0 * t0 * PlumeGradient1(PlumeHash(asuint(i0)), x0);
    precise float t1 = PlumeOne - x1 * x1;
    t1 = t1 * t1;
    precise const float n1 = t1 * t1 * PlumeGradient1(PlumeHash(asuint(PlumeAddWrap(i0, 1))), x1);
    precise const float sum = PlumeNoise1Scale * (n0 + n1);
    return PlumeClampUnit(sum);
}

float PlumeNoise2F(float x, float y) {
    precise const float s = (x + y) * PlumeNoise2Skew;
    precise const float shiftedX = x + s;
    precise const float shiftedY = y + s;
    const float ci = PlumeFloorF(shiftedX);
    const float cj = PlumeFloorF(shiftedY);
    precise const float t = (ci + cj) * PlumeNoise2Unskew;
    precise const float x0 = x - (ci - t);
    precise const float y0 = y - (cj - t);
    const uint xFirst = PlumeMask(y0 < x0);
    precise const float x1 = (x0 - PlumeMaskF(xFirst, PlumeOne)) + PlumeNoise2Unskew;
    precise const float y1 = (y0 - PlumeMaskF(~xFirst, PlumeOne)) + PlumeNoise2Unskew;
    precise const float x2 = (x0 - PlumeOne) + PlumeNoise2UnskewTwice;
    precise const float y2 = (y0 - PlumeOne) + PlumeNoise2UnskewTwice;
    const int i = PlumeFloatToInt(ci);
    const int j = PlumeFloatToInt(cj);
    const int i1 = asint(xFirst & 1u);
    const int j1 = asint(~xFirst & 1u);
    precise const float r0 = PlumeNoise2Radius - x0 * x0 - y0 * y0;
    precise const float r1 = PlumeNoise2Radius - x1 * x1 - y1 * y1;
    precise const float r2 = PlumeNoise2Radius - x2 * x2 - y2 * y2;
    const float n0 = PlumeCorner(r0, PlumeGradient2(PlumeLatticeHash2(i, j), x0, y0));
    const float n1 = PlumeCorner(
        r1, PlumeGradient2(PlumeLatticeHash2(PlumeAddWrap(i, i1), PlumeAddWrap(j, j1)), x1, y1));
    const float n2 = PlumeCorner(
        r2, PlumeGradient2(PlumeLatticeHash2(PlumeAddWrap(i, 1), PlumeAddWrap(j, 1)), x2, y2));
    precise const float sum = PlumeNoise2Scale * ((n0 + n1) + n2);
    return PlumeClampUnit(sum);
}

float PlumeNoise3F(float x, float y, float z) {
    precise const float s = ((x + y) + z) * PlumeNoise3Skew;
    precise const float shiftedX = x + s;
    precise const float shiftedY = y + s;
    precise const float shiftedZ = z + s;
    const float ci = PlumeFloorF(shiftedX);
    const float cj = PlumeFloorF(shiftedY);
    const float ck = PlumeFloorF(shiftedZ);
    precise const float t = ((ci + cj) + ck) * PlumeNoise3Unskew;
    precise const float x0 = x - (ci - t);
    precise const float y0 = y - (cj - t);
    precise const float z0 = z - (ck - t);
    // 꼭짓점 순서다(Gustavson 분기 표와 같은 mask 식).
    const uint xy = PlumeMask(y0 <= x0);
    const uint yz = PlumeMask(z0 <= y0);
    const uint xz = PlumeMask(z0 <= x0);
    const uint i1 = xy & (yz | xz);
    const uint j1 = ~xy & yz;
    const uint k1 = ~(i1 | j1);
    const uint i2 = xy | (yz & xz);
    const uint j2 = ~xy | yz;
    const uint k2 = ~yz | (~xy & xz);
    precise const float x1 = (x0 - PlumeMaskF(i1, PlumeOne)) + PlumeNoise3Unskew;
    precise const float y1 = (y0 - PlumeMaskF(j1, PlumeOne)) + PlumeNoise3Unskew;
    precise const float z1 = (z0 - PlumeMaskF(k1, PlumeOne)) + PlumeNoise3Unskew;
    precise const float x2 = (x0 - PlumeMaskF(i2, PlumeOne)) + PlumeNoise3UnskewTwice;
    precise const float y2 = (y0 - PlumeMaskF(j2, PlumeOne)) + PlumeNoise3UnskewTwice;
    precise const float z2 = (z0 - PlumeMaskF(k2, PlumeOne)) + PlumeNoise3UnskewTwice;
    precise const float x3 = (x0 - PlumeOne) + PlumeNoise3UnskewThrice;
    precise const float y3 = (y0 - PlumeOne) + PlumeNoise3UnskewThrice;
    precise const float z3 = (z0 - PlumeOne) + PlumeNoise3UnskewThrice;
    const int i = PlumeFloatToInt(ci);
    const int j = PlumeFloatToInt(cj);
    const int k = PlumeFloatToInt(ck);
    precise const float r0 = PlumeNoise3Radius - x0 * x0 - y0 * y0 - z0 * z0;
    precise const float r1 = PlumeNoise3Radius - x1 * x1 - y1 * y1 - z1 * z1;
    precise const float r2 = PlumeNoise3Radius - x2 * x2 - y2 * y2 - z2 * z2;
    precise const float r3 = PlumeNoise3Radius - x3 * x3 - y3 * y3 - z3 * z3;
    const float n0 = PlumeCorner(r0, PlumeGradient3(PlumeLatticeHash3(i, j, k), x0, y0, z0));
    const float n1 = PlumeCorner(
        r1, PlumeGradient3(PlumeLatticeHash3(PlumeAddWrap(i, asint(i1 & 1u)),
                                             PlumeAddWrap(j, asint(j1 & 1u)),
                                             PlumeAddWrap(k, asint(k1 & 1u))),
                           x1, y1, z1));
    const float n2 = PlumeCorner(
        r2, PlumeGradient3(PlumeLatticeHash3(PlumeAddWrap(i, asint(i2 & 1u)),
                                             PlumeAddWrap(j, asint(j2 & 1u)),
                                             PlumeAddWrap(k, asint(k2 & 1u))),
                           x2, y2, z2));
    const float n3 = PlumeCorner(
        r3, PlumeGradient3(PlumeLatticeHash3(PlumeAddWrap(i, 1), PlumeAddWrap(j, 1),
                                             PlumeAddWrap(k, 1)),
                           x3, y3, z3));
    precise const float sum = PlumeNoise3Scale * (((n0 + n1) + n2) + n3);
    return PlumeClampUnit(sum);
}

// UE VVM_SafeIntDivide: 0으로 나누면 0, INT32_MIN / −1은 INT32_MAX.
int PlumeDivideI(int a, int b) {
    // 0 쪽 버림 나눗셈을 크기의 uint 나눗셈과 부호로 한다(FXC의 부호 있는 나눗셈 경고를 피하고 값은
    // C++ a / b와 같음). INT32_MIN의 크기 0x80000000도 uint로 정확하다. 0으로 나누기는 분모를 1로
    // 바꿔 나눈 뒤 0을 고른다. return은 하나다(이른 return은 SPIRV-Cross HLSL 5.0 출력에서
    // do-while(false)가 되어 FXC 경고 X3557을 낸다).
    const bool zero = b == 0;
    const bool overflow = b == -1 && a == asint(PlumeSignMask);
    const uint sign = asuint(a ^ b) & PlumeSignMask;
    const uint magnitudeA = a < 0 ? 0u - asuint(a) : asuint(a);
    const uint magnitudeB = zero ? 1u : (b < 0 ? 0u - asuint(b) : asuint(b));
    const uint quotient = magnitudeA / magnitudeB;
    const int signedQuotient = asint(sign != 0u ? 0u - quotient : quotient);
    return zero ? 0 : (overflow ? 0x7FFFFFFF : signedQuotient);
}

// ---- 연산(7.12절 — 이름은 VM 연산 이름) ----

uint PlumeOp_add(uint a, uint b) {
    precise const float result = asfloat(a) + asfloat(b);
    return asuint(result);
}

uint PlumeOp_sub(uint a, uint b) {
    precise const float result = asfloat(a) - asfloat(b);
    return asuint(result);
}

uint PlumeOp_mul(uint a, uint b) {
    precise const float result = asfloat(a) * asfloat(b);
    return asuint(result);
}

uint PlumeOp_div(uint a, uint b) {
    return asuint(PlumeGuardedDiv(asfloat(a), asfloat(b)));
}

// a × b + c, 반올림 두 번(융합 금지).
uint PlumeOp_mad(uint a, uint b, uint c) {
    precise const float product = asfloat(a) * asfloat(b);
    precise const float result = product + asfloat(c);
    return asuint(result);
}

// b × c + a × (1 − c)(UE VectorLerp 식 순서).
uint PlumeOp_lerp(uint a, uint b, uint c) {
    precise const float result =
        asfloat(b) * asfloat(c) + asfloat(a) * (PlumeOne - asfloat(c));
    return asuint(result);
}

uint PlumeOp_rcp(uint a) {
    return asuint(PlumeGuardedDiv(PlumeOne, asfloat(a)));
}

uint PlumeOp_rsq(uint a) {
    return asuint(PlumeGuardedRsq(asfloat(a)));
}

uint PlumeOp_sqrt(uint a) {
    return asuint(PlumeGuardedSqrt(asfloat(a)));
}

uint PlumeOp_neg(uint a) {
    return a ^ PlumeSignMask;
}

uint PlumeOp_abs(uint a) {
    return a & ~PlumeSignMask;
}

uint PlumeOp_exp(uint a) {
    return asuint(PlumeExpF(asfloat(a)));
}

uint PlumeOp_exp2(uint a) {
    return asuint(PlumeExp2F(asfloat(a)));
}

uint PlumeOp_log(uint a) {
    return asuint(PlumeLogF(asfloat(a)));
}

uint PlumeOp_log2(uint a) {
    return asuint(PlumeLog2F(asfloat(a)));
}

uint PlumeOp_sin(uint a) {
    return asuint(PlumeSinF(asfloat(a)));
}

uint PlumeOp_cos(uint a) {
    return asuint(PlumeCosF(asfloat(a)));
}

uint PlumeOp_tan(uint a) {
    return asuint(PlumeTanF(asfloat(a)));
}

uint PlumeOp_asin(uint a) {
    const float value = asfloat(a);
    return asuint(PlumeAtan2F(value, PlumeAcosSide(value)));
}

uint PlumeOp_acos(uint a) {
    const float value = asfloat(a);
    return asuint(PlumeAtan2F(PlumeAcosSide(value), value));
}

uint PlumeOp_atan(uint a) {
    return asuint(PlumeAtanF(asfloat(a)));
}

uint PlumeOp_atan2(uint a, uint b) {
    return asuint(PlumeAtan2F(asfloat(a), asfloat(b)));
}

uint PlumeOp_ceil(uint a) {
    return asuint(PlumeCeilF(asfloat(a)));
}

uint PlumeOp_floor(uint a) {
    return asuint(PlumeFloorF(asfloat(a)));
}

uint PlumeOp_fmod(uint a, uint b) {
    return asuint(PlumeFmodF(asfloat(a), asfloat(b)));
}

// a − floor(a)(HLSL frac과 같은 뜻 — UE VM의 a − trunc(a)가 아님).
uint PlumeOp_frac(uint a) {
    const float value = asfloat(a);
    precise const float result = value - PlumeFloorF(value);
    return asuint(result);
}

uint PlumeOp_trunc(uint a) {
    return asuint(PlumeTruncF(asfloat(a)));
}

uint PlumeOp_clamp(uint a, uint lo, uint hi) {
    return asuint(PlumeMinF(PlumeMaxF(asfloat(a), asfloat(lo)), asfloat(hi)));
}

uint PlumeOp_min(uint a, uint b) {
    return asuint(PlumeMinF(asfloat(a), asfloat(b)));
}

uint PlumeOp_max(uint a, uint b) {
    return asuint(PlumeMaxF(asfloat(a), asfloat(b)));
}

uint PlumeOp_pow(uint a, uint b) {
    return asuint(PlumePowF(asfloat(a), asfloat(b)));
}

uint PlumeOp_round(uint a) {
    return asuint(PlumeRoundF(asfloat(a)));
}

// a > 0 → 1, a < 0 → −1, 그 밖(±0·NaN) 0.
uint PlumeOp_sign(uint a) {
    const float value = asfloat(a);
    return (PlumeMask(0.0 < value) & asuint(PlumeOne)) | (PlumeMask(value < 0.0) & asuint(-PlumeOne));
}

// step(a, b) = b ≥ a ? 1 : 0.
uint PlumeOp_step(uint a, uint b) {
    return PlumeMask(asfloat(a) <= asfloat(b)) & asuint(PlumeOne);
}

// random(a) = Rand01 × a. seedHash·row·site는 백엔드가 넘긴다(8.25.4절, PUD475).
uint PlumeOp_random(uint a, uint seedHash, uint row, uint site) {
    precise const float result = PlumeRandom01(seedHash, row, site) * asfloat(a);
    return asuint(result);
}

uint PlumeOp_noise(uint a) {
    return asuint(PlumeNoise1F(asfloat(a)));
}

uint PlumeOp_cmplt(uint a, uint b) {
    return PlumeMask(asfloat(a) < asfloat(b));
}

uint PlumeOp_cmple(uint a, uint b) {
    return PlumeMask(asfloat(a) <= asfloat(b));
}

uint PlumeOp_cmpgt(uint a, uint b) {
    return PlumeMask(asfloat(b) < asfloat(a));
}

uint PlumeOp_cmpge(uint a, uint b) {
    return PlumeMask(asfloat(b) <= asfloat(a));
}

uint PlumeOp_cmpeq(uint a, uint b) {
    return PlumeMask(asfloat(a) == asfloat(b));
}

// NaN이면 참이다(cmpeq의 부정).
uint PlumeOp_cmpneq(uint a, uint b) {
    return ~PlumeMask(asfloat(a) == asfloat(b));
}

uint PlumeOp_select(uint mask, uint a, uint b) {
    return PlumeSelectBits(mask, a, b);
}

uint PlumeOp_addi(uint a, uint b) {
    return a + b;
}

uint PlumeOp_subi(uint a, uint b) {
    return a - b;
}

uint PlumeOp_muli(uint a, uint b) {
    return a * b;
}

uint PlumeOp_divi(uint a, uint b) {
    return asuint(PlumeDivideI(asint(a), asint(b)));
}

uint PlumeOp_clampi(uint a, uint lo, uint hi) {
    return asuint(PlumeMinI(PlumeMaxI(asint(a), asint(lo)), asint(hi)));
}

uint PlumeOp_mini(uint a, uint b) {
    return asuint(PlumeMinI(asint(a), asint(b)));
}

uint PlumeOp_maxi(uint a, uint b) {
    return asuint(PlumeMaxI(asint(a), asint(b)));
}

// absi(INT32_MIN) = INT32_MIN.
uint PlumeOp_absi(uint a) {
    const uint sign = asuint(asint(a) >> 31);
    return (a ^ sign) - sign;
}

uint PlumeOp_negi(uint a) {
    return 0u - a;
}

uint PlumeOp_signi(uint a) {
    const int value = asint(a);
    return (PlumeMask(value > 0) & 1u) | PlumeMask(value < 0);
}

// randomi(a) = f2i(Rand01 × i2f(a)).
uint PlumeOp_randomi(uint a, uint seedHash, uint row, uint site) {
    precise const float scaled = PlumeRandom01(seedHash, row, site) * (float)asint(a);
    return asuint(PlumeFloatToInt(scaled));
}

uint PlumeOp_cmplti(uint a, uint b) {
    return PlumeMask(asint(a) < asint(b));
}

uint PlumeOp_cmplei(uint a, uint b) {
    return PlumeMask(asint(a) <= asint(b));
}

uint PlumeOp_cmpgti(uint a, uint b) {
    return PlumeMask(asint(a) > asint(b));
}

uint PlumeOp_cmpgei(uint a, uint b) {
    return PlumeMask(asint(a) >= asint(b));
}

uint PlumeOp_cmpeqi(uint a, uint b) {
    return PlumeMask(a == b);
}

uint PlumeOp_cmpneqi(uint a, uint b) {
    return PlumeMask(a != b);
}

uint PlumeOp_bit_and(uint a, uint b) {
    return a & b;
}

uint PlumeOp_bit_or(uint a, uint b) {
    return a | b;
}

uint PlumeOp_bit_xor(uint a, uint b) {
    return a ^ b;
}

uint PlumeOp_bit_not(uint a) {
    return ~a;
}

// a << (b & 31).
uint PlumeOp_bit_lshift(uint a, uint b) {
    return a << (b & 31u);
}

// 산술 a >> (b & 31)(HLSL int >> — UE VM의 논리 shift가 아님).
uint PlumeOp_bit_rshift(uint a, uint b) {
    return asuint(asint(a) >> (b & 31u));
}

uint PlumeOp_logic_and(uint a, uint b) {
    return a & b;
}

uint PlumeOp_logic_or(uint a, uint b) {
    return a | b;
}

uint PlumeOp_logic_xor(uint a, uint b) {
    return a ^ b;
}

uint PlumeOp_logic_not(uint a) {
    return ~a;
}

uint PlumeOp_f2i(uint a) {
    return asuint(PlumeFloatToInt(asfloat(a)));
}

uint PlumeOp_i2f(uint a) {
    return asuint((float)asint(a));
}

uint PlumeOp_f2b(uint a) {
    return PlumeMask(0.0 < asfloat(a));
}

uint PlumeOp_b2f(uint a) {
    return a & asuint(PlumeOne);
}

uint PlumeOp_i2b(uint a) {
    return PlumeMask(asint(a) > 0);
}

uint PlumeOp_b2i(uint a) {
    return a & 1u;
}

uint PlumeOp_noise2D(uint a, uint b) {
    return asuint(PlumeNoise2F(asfloat(a), asfloat(b)));
}

uint PlumeOp_noise3D(uint a, uint b, uint c) {
    return asuint(PlumeNoise3F(asfloat(a), asfloat(b), asfloat(c)));
}

// slot 아래 16 bit를 binary16으로 읽어 정확 변환한다.
uint PlumeOp_half_to_float(uint a) {
    return asuint(DecodeHalf(a & 0xFFFFu));
}

uint PlumeOp_fasi(uint a) {
    return a;
}

uint PlumeOp_iasf(uint a) {
    return a;
}
