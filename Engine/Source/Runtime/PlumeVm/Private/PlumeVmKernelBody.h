#pragma once

// 폭별 해석기 kernel 본문이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.12·7.13절). 해석기 번역 단위가
// lane 헤더와 PlumeVmChunk.h 다음에 한 번 include한다. 번역 단위는 첫 include 앞에서 다음 매크로를
// 정한다.
//   PLUME_VM_NAMESPACE  lane 헤더의 namespace 이름(rocks::detail 아래)
//   PLUME_VM_KERNEL     kernel 함수 속성(AVX2만 target 속성, 나머지는 빈 값)
//   PLUME_VM_ENTRY      rocks::detail의 진입 함수 이름(PlumeVmChunk.h 선언)
// 본문은 lane 기본 연산만 쓴다. 초월 함수·반올림·해시·noise가 모든 폭에서 같은 순서의 같은 IEEE
// 연산이라 결과 bit가 폭·아키텍처와 무관하다.

namespace rocks::detail::PLUME_VM_NAMESPACE {

// ---- 상수 ----

inline constexpr uint32 SignMask = 0x80000000u;
inline constexpr uint32 AllOnes = NumericLimits<uint32>::Max();
inline constexpr float One = 1.0f;
inline constexpr float GuardEpsilon =
    1.0e-8f;                                  // UE VectorVM Epsilon(div·rcp·rsq·sqrt·pow·fmod 보호)
inline constexpr float TwoPow23 = 8388608.0f; // 이 크기 이상의 float는 정수다
inline constexpr float TwoPow31 = 2147483648.0f;
inline constexpr float MinNormal = 1.17549435e-38f; // 2^-126
inline constexpr float TwoPow25 = 33554432.0f;
inline constexpr uint32 PositiveInfinityBits = 0x7F800000u;
inline constexpr uint32 QuietNaNBits = 0x7FC00000u;
inline constexpr float Pi = 3.14159265358979323846f;
inline constexpr float HalfPi = 1.57079632679489661923f;
inline constexpr float QuarterPi = 0.78539816339744830962f;
inline constexpr float FourOverPi = 1.27323954473516f;
// π/4의 Cody-Waite 다섯 조각이다. 앞 넷은 유효 bit 10개라 축소 배수 j < 2^14(|a| < 12867)이면 j ·
// 조각이 정확하고, 다섯째는 나머지를 float로 반올림한 값이다(합과 π/4의 차 < 1e-21).
inline constexpr float QuarterPiPart1 = 0x1.92p-1f;
inline constexpr float QuarterPiPart2 = 0x1.fb8p-13f;
inline constexpr float QuarterPiPart3 = -0x1.5ep-24f;
inline constexpr float QuarterPiPart4 = 0x1.0b8p-35f;
inline constexpr float QuarterPiPart5 = -0x1.cf72cep-46f;
// 삼각 함수 범위 축소의 정수 변환이 넘치지 않는 상한이다(이 위는 결정적이지만 정확도 보장 밖).
inline constexpr float TrigReductionLimit = 1.0e9f;
// float π·π/2·π/4와 참값의 차다(역삼각 함수의 마지막 덧셈에 더한다).
inline constexpr float PiLow = -8.742277657347586e-08f;
inline constexpr float HalfPiLow = -4.371138828673793e-08f;
inline constexpr float QuarterPiLow = -2.1855694143368964e-08f;
inline constexpr float Log2E = 1.44269504088896341f;
inline constexpr float Ln2Part1 = 0.693359375f;
inline constexpr float Ln2Part2 = -2.12194440e-4f;
inline constexpr float Log2EMinusOne = 0.44269504088896340735992f;
inline constexpr float SqrtHalf = 0.707106781186547524f;
inline constexpr float TanPi8 = 0.4142135623730950f;
inline constexpr float Tan3Pi8 = 2.414213562373095f;
inline constexpr float RandomScale = 1.0f / 16777216.0f; // 2^-24
inline constexpr uint32 HashMultiplier1 = 0x7FEB352Du;
inline constexpr uint32 HashMultiplier2 = 0x846CA68Bu;
// simplex noise 상수다(Gustavson).
inline constexpr float Noise1Scale = 0.395f;
inline constexpr float Noise2Skew = 0.366025403f;   // (√3 − 1) / 2
inline constexpr float Noise2Unskew = 0.211324865f; // (3 − √3) / 6
inline constexpr float Noise2Radius = 0.5f;
inline constexpr float Noise2Scale = 70.0f;
inline constexpr float Noise3Skew = 0.333333333f;
inline constexpr float Noise3Unskew = 0.166666667f;
inline constexpr float Noise3Radius = 0.6f;
inline constexpr float Noise3Scale = 32.0f;

// ---- 공통 기본 연산 ----

PLUME_VM_KERNEL inline VecI Select(VecI mask, VecI a, VecI b) noexcept {
    return OrI(AndI(mask, a), AndNotI(mask, b));
}

PLUME_VM_KERNEL inline VecF SelectF(VecI mask, VecF a, VecF b) noexcept {
    return AsF(Select(mask, AsI(a), AsI(b)));
}

PLUME_VM_KERNEL inline VecF MaskF(VecI mask, VecF a) noexcept {
    return AsF(AndI(mask, AsI(a)));
}

PLUME_VM_KERNEL inline VecI NotI(VecI a) noexcept {
    return XorI(a, SplatI(AllOnes));
}

PLUME_VM_KERNEL inline VecI CmpGtI(VecI a, VecI b) noexcept {
    return CmpLtI(b, a);
}

PLUME_VM_KERNEL inline VecI SignOf(VecF a) noexcept {
    return AndI(AsI(a), SplatI(SignMask));
}

PLUME_VM_KERNEL inline VecF XorSign(VecF a, VecI sign) noexcept {
    return AsF(XorI(AsI(a), sign));
}

PLUME_VM_KERNEL inline VecF AbsF(VecF a) noexcept {
    return AsF(AndNotI(SplatI(SignMask), AsI(a)));
}

PLUME_VM_KERNEL inline VecF NegF(VecF a) noexcept {
    return AsF(XorI(AsI(a), SplatI(SignMask)));
}

PLUME_VM_KERNEL inline VecI IsNaNF(VecF a) noexcept {
    return NotI(CmpEqF(a, a));
}

PLUME_VM_KERNEL inline VecF InfinityF() noexcept {
    return AsF(SplatI(PositiveInfinityBits));
}

PLUME_VM_KERNEL inline VecF NaNF() noexcept {
    return AsF(SplatI(QuietNaNBits));
}

// a < b ? a : b(NaN이면 b) — SSE minps 규칙.
PLUME_VM_KERNEL inline VecF MinF(VecF a, VecF b) noexcept {
    return SelectF(CmpLtF(a, b), a, b);
}

// a > b ? a : b(NaN이면 b).
PLUME_VM_KERNEL inline VecF MaxF(VecF a, VecF b) noexcept {
    return SelectF(CmpLtF(b, a), a, b);
}

PLUME_VM_KERNEL inline VecI MinI(VecI a, VecI b) noexcept {
    return Select(CmpLtI(a, b), a, b);
}

PLUME_VM_KERNEL inline VecI MaxI(VecI a, VecI b) noexcept {
    return Select(CmpLtI(b, a), a, b);
}

// ---- 반올림(IEEE, −0 보존) ----

PLUME_VM_KERNEL inline VecF TruncF(VecF a) noexcept {
    const VecI small = CmpLtF(AbsF(a), SplatF(TwoPow23));
    const VecF safe = MaskF(small, a);
    const VecF truncated = AsF(OrI(AsI(CvtIF(CvtTruncI(safe))), SignOf(a)));
    return SelectF(small, truncated, a);
}

PLUME_VM_KERNEL inline VecF FloorF(VecF a) noexcept {
    const VecF truncated = TruncF(a);
    return SelectF(CmpLtF(a, truncated), SubF(truncated, SplatF(One)), truncated);
}

PLUME_VM_KERNEL inline VecF CeilF(VecF a) noexcept {
    const VecF truncated = TruncF(a);
    return SelectF(CmpLtF(truncated, a), AddF(truncated, SplatF(One)), truncated);
}

// 가장 가까운 정수, 반은 짝수다(2^23을 더하고 빼면 기본 반올림이 정수 자리에서 일어난다).
PLUME_VM_KERNEL inline VecF RoundF(VecF a) noexcept {
    const VecF magnitude = AbsF(a);
    const VecI small = CmpLtF(magnitude, SplatF(TwoPow23));
    const VecF rounded = SubF(AddF(magnitude, SplatF(TwoPow23)), SplatF(TwoPow23));
    return SelectF(small, AsF(OrI(AsI(rounded), SignOf(a))), a);
}

// 0 쪽 버림, NaN → 0, 범위 밖은 포화(D3D 변환 규칙).
PLUME_VM_KERNEL inline VecI FloatToInt(VecF a) noexcept {
    const VecF limit = SplatF(TwoPow31);
    const VecI inRange = CmpLtF(AbsF(a), limit);
    VecI result = AndI(inRange, CvtTruncI(MaskF(inRange, a)));
    result =
        Select(CmpLeF(limit, a), SplatI(static_cast<uint32>(NumericLimits<int32>::Max())), result);
    return Select(CmpLeF(a, NegF(limit)), SplatI(SignMask), result);
}

// ---- 보호된 나눗셈·제곱근(UE VectorVM Epsilon) ----

PLUME_VM_KERNEL inline VecF GuardedDiv(VecF a, VecF b) noexcept {
    const VecI guard = CmpLtF(SplatF(GuardEpsilon), AbsF(b));
    return MaskF(guard, DivF(a, SelectF(guard, b, SplatF(One))));
}

PLUME_VM_KERNEL inline VecF GuardedSqrt(VecF a) noexcept {
    const VecI guard = CmpLtF(SplatF(GuardEpsilon), a);
    return MaskF(guard, SqrtF(SelectF(guard, a, SplatF(One))));
}

PLUME_VM_KERNEL inline VecF GuardedRsq(VecF a) noexcept {
    const VecI guard = CmpLtF(SplatF(GuardEpsilon), a);
    return MaskF(guard, DivF(SplatF(One), SqrtF(SelectF(guard, a, SplatF(One)))));
}

PLUME_VM_KERNEL inline VecF Fmod(VecF a, VecF b) noexcept {
    const VecI guard = CmpLtF(SplatF(GuardEpsilon), AbsF(b));
    const VecF divisor = SelectF(guard, b, SplatF(One));
    const VecF quotient = TruncF(DivF(a, divisor));
    return MaskF(guard, SubF(a, MulF(divisor, quotient)));
}

// x · 2^n이다. n은 −151–129이고 두 번 곱해 비정규 결과도 한 번만 반올림한다.
PLUME_VM_KERNEL inline VecF ScaleByPowerOfTwo(VecF x, VecI n) noexcept {
    const VecI first = ShrAI<1>(n);
    const VecI second = SubI(n, first);
    const VecF scale1 = AsF(ShlI<23>(AddI(first, SplatI(127))));
    const VecF scale2 = AsF(ShlI<23>(AddI(second, SplatI(127))));
    return MulF(MulF(x, scale1), scale2);
}

// ---- 삼각 함수(Cephes sinf·cosf·tanf) ----

// |a|를 π/4 배수 j(짝수로 올림)와 나머지 x로 나눈다.
PLUME_VM_KERNEL inline void ReduceQuarterPi(VecF magnitude, VecF& remainder,
                                            VecI& octant) noexcept {
    const VecF clamped = MinF(magnitude, SplatF(TrigReductionLimit));
    VecI j = CvtTruncI(MulF(clamped, SplatF(FourOverPi)));
    j = AddI(j, AndI(j, SplatI(1)));
    const VecF y = CvtIF(j);
    VecF x = SubF(magnitude, MulF(y, SplatF(QuarterPiPart1)));
    x = SubF(x, MulF(y, SplatF(QuarterPiPart2)));
    x = SubF(x, MulF(y, SplatF(QuarterPiPart3)));
    x = SubF(x, MulF(y, SplatF(QuarterPiPart4)));
    remainder = SubF(x, MulF(y, SplatF(QuarterPiPart5)));
    octant = j;
}

PLUME_VM_KERNEL inline VecF SinPolynomial(VecF x, VecF z) noexcept {
    VecF poly = AddF(MulF(SplatF(-1.9515295891E-4f), z), SplatF(8.3321608736E-3f));
    poly = SubF(MulF(poly, z), SplatF(1.6666654611E-1f));
    return AddF(MulF(MulF(poly, z), x), x);
}

PLUME_VM_KERNEL inline VecF CosPolynomial(VecF z) noexcept {
    VecF poly = SubF(MulF(SplatF(2.443315711809948E-5f), z), SplatF(1.388731625493765E-3f));
    poly = AddF(MulF(poly, z), SplatF(4.166664568298827E-2f));
    VecF y = MulF(MulF(poly, z), z);
    y = SubF(y, MulF(SplatF(0.5f), z));
    return AddF(y, SplatF(One));
}

// 유한하지 않은 입력(±∞·NaN)은 NaN이다.
PLUME_VM_KERNEL inline VecF FiniteOrNaN(VecF magnitude, VecF value) noexcept {
    return SelectF(CmpLtF(magnitude, InfinityF()), value, NaNF());
}

PLUME_VM_KERNEL inline VecF SinF(VecF a) noexcept {
    const VecF magnitude = AbsF(a);
    VecF x;
    VecI j;
    ReduceQuarterPi(magnitude, x, j);
    const VecI sign = XorI(SignOf(a), ShlI<29>(AndI(j, SplatI(4))));
    const VecF z = MulF(x, x);
    const VecI usesCos = CmpEqI(AndI(AddI(j, SplatI(1)), SplatI(2)), SplatI(2));
    const VecF y = SelectF(usesCos, CosPolynomial(z), SinPolynomial(x, z));
    return FiniteOrNaN(magnitude, XorSign(y, sign));
}

PLUME_VM_KERNEL inline VecF CosF(VecF a) noexcept {
    const VecF magnitude = AbsF(a);
    VecF x;
    VecI j;
    ReduceQuarterPi(magnitude, x, j);
    const VecI sign = XorI(ShlI<29>(AndI(j, SplatI(4))), ShlI<30>(AndI(j, SplatI(2))));
    const VecF z = MulF(x, x);
    const VecI usesSin = CmpEqI(AndI(AddI(j, SplatI(1)), SplatI(2)), SplatI(2));
    const VecF y = SelectF(usesSin, SinPolynomial(x, z), CosPolynomial(z));
    return FiniteOrNaN(magnitude, XorSign(y, sign));
}

PLUME_VM_KERNEL inline VecF TanF(VecF a) noexcept {
    const VecF magnitude = AbsF(a);
    VecF x;
    VecI j;
    ReduceQuarterPi(magnitude, x, j);
    const VecF zz = MulF(x, x);
    VecF poly = AddF(MulF(SplatF(9.38540185543E-3f), zz), SplatF(3.11992232697E-3f));
    poly = AddF(MulF(poly, zz), SplatF(2.44301354525E-2f));
    poly = AddF(MulF(poly, zz), SplatF(5.34112807005E-2f));
    poly = AddF(MulF(poly, zz), SplatF(1.33387994085E-1f));
    poly = AddF(MulF(poly, zz), SplatF(3.33331568548E-1f));
    VecF y = AddF(MulF(MulF(poly, zz), x), x);
    // 홀수 사분면은 −1/y다. y = ±0이면 ∓∞(0 나누기를 피해 직접 만든다).
    const VecI zero = CmpEqF(y, SplatF(0.0f));
    const VecF reciprocal = SelectF(zero, XorSign(NegF(InfinityF()), SignOf(y)),
                                    DivF(SplatF(-One), SelectF(zero, SplatF(One), y)));
    y = SelectF(CmpEqI(AndI(j, SplatI(2)), SplatI(2)), reciprocal, y);
    return FiniteOrNaN(magnitude, XorSign(y, SignOf(a)));
}

// ---- 지수·로그(Cephes expf·exp2f·logf·log2f) ----

PLUME_VM_KERNEL inline VecF ExpF(VecF a) noexcept {
    const VecF clamped = MaxF(MinF(a, SplatF(89.0f)), SplatF(-104.0f));
    const VecF z = FloorF(AddF(MulF(SplatF(Log2E), clamped), SplatF(0.5f)));
    VecF x = SubF(clamped, MulF(z, SplatF(Ln2Part1)));
    x = SubF(x, MulF(z, SplatF(Ln2Part2)));
    const VecF xx = MulF(x, x);
    VecF poly = AddF(MulF(SplatF(1.9875691500E-4f), x), SplatF(1.3981999507E-3f));
    poly = AddF(MulF(poly, x), SplatF(8.3334519073E-3f));
    poly = AddF(MulF(poly, x), SplatF(4.1665795894E-2f));
    poly = AddF(MulF(poly, x), SplatF(1.6666665459E-1f));
    poly = AddF(MulF(poly, x), SplatF(5.0000001201E-1f));
    const VecF y = AddF(AddF(MulF(poly, xx), x), SplatF(One));
    const VecF result = ScaleByPowerOfTwo(y, CvtTruncI(z));
    return SelectF(IsNaNF(a), a, result);
}

PLUME_VM_KERNEL inline VecF Exp2F(VecF a) noexcept {
    const VecF clamped = MaxF(MinF(a, SplatF(129.0f)), SplatF(-151.0f));
    VecF whole = FloorF(clamped);
    VecF x = SubF(clamped, whole);
    const VecI up = CmpLtF(SplatF(0.5f), x);
    whole = AddF(whole, MaskF(up, SplatF(One)));
    x = SubF(x, MaskF(up, SplatF(One)));
    VecF poly = AddF(MulF(SplatF(1.535336188319500E-4f), x), SplatF(1.339887440266574E-3f));
    poly = AddF(MulF(poly, x), SplatF(9.618437357674640E-3f));
    poly = AddF(MulF(poly, x), SplatF(5.550332471162809E-2f));
    poly = AddF(MulF(poly, x), SplatF(2.402264791363012E-1f));
    poly = AddF(MulF(poly, x), SplatF(6.931472028550421E-1f));
    const VecF y = AddF(MulF(poly, x), SplatF(One));
    const VecF result = ScaleByPowerOfTwo(y, CvtTruncI(whole));
    return SelectF(IsNaNF(a), a, result);
}

// 양의 유한 x를 m ∈ [√½, √2) − 1과 지수 e로 나눈다(Cephes frexp 뒤 보정).
PLUME_VM_KERNEL inline void SplitLog(VecF positive, VecF& m, VecI& e) noexcept {
    const VecI subnormal = CmpLtF(positive, SplatF(MinNormal));
    const VecF scaled = SelectF(subnormal, MulF(positive, SplatF(TwoPow25)), positive);
    const VecI bits = AsI(scaled);
    e = SubI(SubI(ShrLI<23>(bits), SplatI(126)), AndI(subnormal, SplatI(25)));
    VecF mantissa = AsF(OrI(AndI(bits, SplatI(0x007FFFFFu)), SplatI(0x3F000000u)));
    const VecI low = CmpLtF(mantissa, SplatF(SqrtHalf));
    e = AddI(e, low); // low는 −1 mask다
    m = SelectF(low, SubF(AddF(mantissa, mantissa), SplatF(One)), SubF(mantissa, SplatF(One)));
}

PLUME_VM_KERNEL inline VecF LogPolynomial(VecF x, VecF z) noexcept {
    VecF poly = SubF(MulF(SplatF(7.0376836292E-2f), x), SplatF(1.1514610310E-1f));
    poly = AddF(MulF(poly, x), SplatF(1.1676998740E-1f));
    poly = SubF(MulF(poly, x), SplatF(1.2420140846E-1f));
    poly = AddF(MulF(poly, x), SplatF(1.4249322787E-1f));
    poly = SubF(MulF(poly, x), SplatF(1.6668057665E-1f));
    poly = AddF(MulF(poly, x), SplatF(2.0000714765E-1f));
    poly = SubF(MulF(poly, x), SplatF(2.4999993993E-1f));
    poly = AddF(MulF(poly, x), SplatF(3.3333331174E-1f));
    return MulF(MulF(poly, x), z);
}

// a > 0 ? ln a : 0(UE VectorVM 보호 — 0·음수·NaN은 0).
PLUME_VM_KERNEL inline VecF LogF(VecF a) noexcept {
    const VecI guard = CmpLtF(SplatF(0.0f), a);
    VecF x;
    VecI e;
    SplitLog(SelectF(guard, a, SplatF(One)), x, e);
    const VecF fe = CvtIF(e);
    const VecF z = MulF(x, x);
    VecF y = LogPolynomial(x, z);
    y = AddF(y, MulF(SplatF(Ln2Part2), fe));
    y = AddF(y, MulF(SplatF(-0.5f), z));
    VecF result = AddF(x, y);
    result = AddF(result, MulF(SplatF(Ln2Part1), fe));
    result = SelectF(CmpEqF(a, InfinityF()), a, result);
    return MaskF(guard, result);
}

// IEEE 특수값: ±0 → −∞, 음수 → NaN, NaN → NaN, +∞ → +∞.
PLUME_VM_KERNEL inline VecF Log2F(VecF a) noexcept {
    const VecI positive = CmpLtF(SplatF(0.0f), a);
    VecF x;
    VecI e;
    SplitLog(SelectF(positive, a, SplatF(One)), x, e);
    const VecF z = MulF(x, x);
    VecF y = LogPolynomial(x, z);
    y = AddF(y, MulF(SplatF(-0.5f), z));
    VecF result = MulF(y, SplatF(Log2EMinusOne));
    result = AddF(result, MulF(x, SplatF(Log2EMinusOne)));
    result = AddF(result, y);
    result = AddF(result, x);
    result = AddF(result, CvtIF(e));
    result = SelectF(CmpEqF(a, InfinityF()), a, result);
    result = SelectF(CmpEqF(a, SplatF(0.0f)), NegF(InfinityF()), result);
    result = SelectF(CmpLtF(a, SplatF(0.0f)), NaNF(), result);
    return SelectF(IsNaNF(a), a, result);
}

// a > 1e-8 ? 2^(b · log2 a) : 0.
PLUME_VM_KERNEL inline VecF PowF(VecF a, VecF b) noexcept {
    const VecI guard = CmpLtF(SplatF(GuardEpsilon), a);
    const VecF exponent = MulF(b, Log2F(SelectF(guard, a, SplatF(One))));
    return MaskF(guard, Exp2F(exponent));
}

// ---- 역삼각 함수(Cephes atanf, C99 부록 F atan2) ----

// x ≥ 0(또는 NaN)의 atan이다.
PLUME_VM_KERNEL inline VecF AtanNonNegative(VecF x) noexcept {
    const VecI large = CmpLtF(SplatF(Tan3Pi8), x);
    const VecI middle = AndNotI(large, CmpLtF(SplatF(TanPi8), x));
    const VecF largeX = NegF(DivF(SplatF(One), SelectF(large, x, SplatF(One))));
    const VecF middleX = DivF(SubF(x, SplatF(One)), AddF(x, SplatF(One)));
    const VecF reduced = SelectF(large, largeX, SelectF(middle, middleX, x));
    const VecF base = SelectF(large, SplatF(HalfPi), MaskF(middle, SplatF(QuarterPi)));
    const VecF baseLow = SelectF(large, SplatF(HalfPiLow), MaskF(middle, SplatF(QuarterPiLow)));
    const VecF z = MulF(reduced, reduced);
    VecF poly = SubF(MulF(SplatF(8.05374449538e-2f), z), SplatF(1.38776856032E-1f));
    poly = AddF(MulF(poly, z), SplatF(1.99777106478E-1f));
    poly = SubF(MulF(poly, z), SplatF(3.33329491539E-1f));
    // 작은 항부터 더한다: 다항식 꼬리 + 기준 각의 낮은 조각, 그 뒤 축소 값, 마지막에 기준 각.
    const VecF tail = AddF(MulF(MulF(poly, z), reduced), baseLow);
    return AddF(base, AddF(tail, reduced));
}

PLUME_VM_KERNEL inline VecF AtanF(VecF a) noexcept {
    return XorSign(AtanNonNegative(AbsF(a)), SignOf(a));
}

// 점 (x = b, y = a)의 편각이다.
PLUME_VM_KERNEL inline VecF Atan2F(VecF a, VecF b) noexcept {
    const VecF ax = AbsF(b);
    const VecF ay = AbsF(a);
    const VecI xZero = CmpEqF(ax, SplatF(0.0f));
    VecF base = AtanNonNegative(DivF(ay, SelectF(xZero, SplatF(One), ax)));
    // 상수 각(π/2·π/4)은 float 반올림 차(baseLow)를 따로 둔다. 다항식 결과의 차는 알 수 없어 0이다.
    const VecI yNonZero = NotI(CmpEqF(ay, SplatF(0.0f)));
    base = SelectF(xZero, SplatF(HalfPi), base);
    VecF baseLow = MaskF(AndI(xZero, yNonZero), SplatF(HalfPiLow));
    base = MaskF(yNonZero, base);
    const VecI bothInfinite = AndI(CmpEqF(ax, InfinityF()), CmpEqF(ay, InfinityF()));
    base = SelectF(bothInfinite, SplatF(QuarterPi), base);
    baseLow = SelectF(bothInfinite, SplatF(QuarterPiLow), baseLow);
    const VecI xNegative = ShrAI<31>(AsI(b));
    // x < 0이면 π − base다. base ≥ π/2이면 뺄셈이 정확해 (π − base) + (πlow − baseLow)가 반올림 한
    // 번이다.
    const VecF reflected = AddF(SubF(SplatF(Pi), base), SubF(SplatF(PiLow), baseLow));
    VecF result = SelectF(xNegative, reflected, base);
    result = XorSign(result, SignOf(a));
    return SelectF(OrI(IsNaNF(a), IsNaNF(b)), AddF(a, b), result);
}

PLUME_VM_KERNEL inline VecF AcosSide(VecF a) noexcept {
    return GuardedSqrt(MulF(SubF(SplatF(One), a), AddF(SplatF(One), a)));
}

PLUME_VM_KERNEL inline VecF AcosF(VecF a) noexcept {
    return Atan2F(AcosSide(a), a);
}

PLUME_VM_KERNEL inline VecF AsinF(VecF a) noexcept {
    return Atan2F(a, AcosSide(a));
}

// ---- 해시·난수(7.13절) ----

PLUME_VM_KERNEL inline VecI Hash(VecI x) noexcept {
    x = XorI(x, ShrLI<16>(x));
    x = MulI(x, SplatI(HashMultiplier1));
    x = XorI(x, ShrLI<15>(x));
    x = MulI(x, SplatI(HashMultiplier2));
    return XorI(x, ShrLI<16>(x));
}

PLUME_VM_KERNEL inline VecF Random01(VecI seedHash, VecI row, VecI site) noexcept {
    const VecI hash = Hash(XorI(Hash(XorI(seedHash, row)), site));
    return MulF(CvtIF(ShrLI<8>(hash)), SplatF(RandomScale));
}

// ---- simplex noise(Gustavson, 격자 기울기는 해시로 고른다) ----

PLUME_VM_KERNEL inline VecI LatticeHash2(VecI i, VecI j) noexcept {
    return Hash(XorI(Hash(i), j));
}

PLUME_VM_KERNEL inline VecI LatticeHash3(VecI i, VecI j, VecI k) noexcept {
    return Hash(XorI(Hash(XorI(Hash(i), j)), k));
}

// 1D 기울기: 크기 1 + (h & 7), bit 3이 부호.
PLUME_VM_KERNEL inline VecF Gradient1(VecI hash, VecF x) noexcept {
    const VecF magnitude = CvtIF(AddI(AndI(hash, SplatI(7)), SplatI(1)));
    return MulF(XorSign(magnitude, ShlI<28>(AndI(hash, SplatI(8)))), x);
}

// 2D 기울기 8방향: (1,1) (−1,1) (1,−1) (−1,−1) (1,0) (−1,0) (0,1) (0,−1).
PLUME_VM_KERNEL inline VecF Gradient2(VecI hash, VecF x, VecF y) noexcept {
    const VecI xSign = ShlI<31>(AndI(hash, SplatI(1)));
    const VecI bit2 = CmpEqI(AndI(hash, SplatI(2)), SplatI(2));
    const VecF diagonal = AddF(XorSign(x, xSign), XorSign(y, ShlI<30>(AndI(hash, SplatI(2)))));
    const VecF axis = XorSign(SelectF(bit2, y, x), xSign);
    return SelectF(CmpEqI(AndI(hash, SplatI(4)), SplatI(4)), axis, diagonal);
}

// 3D 기울기 12 모서리(Perlin의 16 경우 대응).
PLUME_VM_KERNEL inline VecF Gradient3(VecI hash, VecF x, VecF y, VecF z) noexcept {
    const VecI h = AndI(hash, SplatI(15));
    const VecI below8 = CmpLtI(h, SplatI(8));
    const VecI below4 = CmpLtI(h, SplatI(4));
    const VecI twelveOrFourteen = CmpEqI(AndI(h, SplatI(13)), SplatI(12));
    const VecF u = SelectF(below8, x, y);
    const VecF v = SelectF(below4, y, SelectF(twelveOrFourteen, x, z));
    return AddF(XorSign(u, ShlI<31>(AndI(h, SplatI(1)))), XorSign(v, ShlI<30>(AndI(h, SplatI(2)))));
}

PLUME_VM_KERNEL inline VecF ClampUnit(VecF value) noexcept {
    return MinF(MaxF(value, SplatF(-One)), SplatF(One));
}

// t⁴ · gradient(t < 0이면 0)이다.
PLUME_VM_KERNEL inline VecF Corner(VecF t, VecF gradient) noexcept {
    const VecF squared = MulF(t, t);
    const VecF value = MulF(MulF(squared, squared), gradient);
    return MaskF(NotI(CmpLtF(t, SplatF(0.0f))), value);
}

PLUME_VM_KERNEL inline VecF Noise1F(VecF x) noexcept {
    const VecF cell = FloorF(x);
    const VecI i0 = FloatToInt(cell);
    const VecF x0 = SubF(x, cell);
    const VecF x1 = SubF(x0, SplatF(One));
    VecF t0 = SubF(SplatF(One), MulF(x0, x0));
    t0 = MulF(t0, t0);
    const VecF n0 = MulF(MulF(t0, t0), Gradient1(Hash(i0), x0));
    VecF t1 = SubF(SplatF(One), MulF(x1, x1));
    t1 = MulF(t1, t1);
    const VecF n1 = MulF(MulF(t1, t1), Gradient1(Hash(AddI(i0, SplatI(1))), x1));
    return ClampUnit(MulF(SplatF(Noise1Scale), AddF(n0, n1)));
}

PLUME_VM_KERNEL inline VecF Noise2F(VecF x, VecF y) noexcept {
    const VecF s = MulF(AddF(x, y), SplatF(Noise2Skew));
    const VecF ci = FloorF(AddF(x, s));
    const VecF cj = FloorF(AddF(y, s));
    const VecF t = MulF(AddF(ci, cj), SplatF(Noise2Unskew));
    const VecF x0 = SubF(x, SubF(ci, t));
    const VecF y0 = SubF(y, SubF(cj, t));
    const VecI xFirst = CmpLtF(y0, x0);
    const VecF x1 = AddF(SubF(x0, MaskF(xFirst, SplatF(One))), SplatF(Noise2Unskew));
    const VecF y1 = AddF(SubF(y0, AsF(AndNotI(xFirst, AsI(SplatF(One))))), SplatF(Noise2Unskew));
    const VecF x2 = AddF(SubF(x0, SplatF(One)), SplatF(2.0f * Noise2Unskew));
    const VecF y2 = AddF(SubF(y0, SplatF(One)), SplatF(2.0f * Noise2Unskew));
    const VecI i = FloatToInt(ci);
    const VecI j = FloatToInt(cj);
    const VecI i1 = AndI(xFirst, SplatI(1));
    const VecI j1 = AndNotI(xFirst, SplatI(1));
    const VecF radius = SplatF(Noise2Radius);
    const VecF n0 = Corner(SubF(SubF(radius, MulF(x0, x0)), MulF(y0, y0)),
                           Gradient2(LatticeHash2(i, j), x0, y0));
    const VecF n1 = Corner(SubF(SubF(radius, MulF(x1, x1)), MulF(y1, y1)),
                           Gradient2(LatticeHash2(AddI(i, i1), AddI(j, j1)), x1, y1));
    const VecF n2 = Corner(SubF(SubF(radius, MulF(x2, x2)), MulF(y2, y2)),
                           Gradient2(LatticeHash2(AddI(i, SplatI(1)), AddI(j, SplatI(1))), x2, y2));
    return ClampUnit(MulF(SplatF(Noise2Scale), AddF(AddF(n0, n1), n2)));
}

PLUME_VM_KERNEL inline VecF Noise3F(VecF x, VecF y, VecF z) noexcept {
    const VecF s = MulF(AddF(AddF(x, y), z), SplatF(Noise3Skew));
    const VecF ci = FloorF(AddF(x, s));
    const VecF cj = FloorF(AddF(y, s));
    const VecF ck = FloorF(AddF(z, s));
    const VecF t = MulF(AddF(AddF(ci, cj), ck), SplatF(Noise3Unskew));
    const VecF x0 = SubF(x, SubF(ci, t));
    const VecF y0 = SubF(y, SubF(cj, t));
    const VecF z0 = SubF(z, SubF(ck, t));
    // 꼭짓점 순서다(Gustavson 분기 표와 같은 mask 식).
    const VecI xy = CmpLeF(y0, x0); // x0 ≥ y0
    const VecI yz = CmpLeF(z0, y0); // y0 ≥ z0
    const VecI xz = CmpLeF(z0, x0); // x0 ≥ z0
    const VecI i1 = AndI(xy, OrI(yz, xz));
    const VecI j1 = AndNotI(xy, yz);
    const VecI k1 = NotI(OrI(i1, j1));
    const VecI i2 = OrI(xy, AndI(yz, xz));
    const VecI j2 = OrI(NotI(xy), yz);
    const VecI k2 = OrI(NotI(yz), AndNotI(xy, NotI(xz)));
    const VecF one = SplatF(One);
    const VecF x1 = AddF(SubF(x0, MaskF(i1, one)), SplatF(Noise3Unskew));
    const VecF y1 = AddF(SubF(y0, MaskF(j1, one)), SplatF(Noise3Unskew));
    const VecF z1 = AddF(SubF(z0, MaskF(k1, one)), SplatF(Noise3Unskew));
    const VecF x2 = AddF(SubF(x0, MaskF(i2, one)), SplatF(2.0f * Noise3Unskew));
    const VecF y2 = AddF(SubF(y0, MaskF(j2, one)), SplatF(2.0f * Noise3Unskew));
    const VecF z2 = AddF(SubF(z0, MaskF(k2, one)), SplatF(2.0f * Noise3Unskew));
    const VecF x3 = AddF(SubF(x0, one), SplatF(3.0f * Noise3Unskew));
    const VecF y3 = AddF(SubF(y0, one), SplatF(3.0f * Noise3Unskew));
    const VecF z3 = AddF(SubF(z0, one), SplatF(3.0f * Noise3Unskew));
    const VecI i = FloatToInt(ci);
    const VecI j = FloatToInt(cj);
    const VecI k = FloatToInt(ck);
    const VecI unit = SplatI(1);
    const VecF radius = SplatF(Noise3Radius);
    const VecF n0 = Corner(SubF(SubF(SubF(radius, MulF(x0, x0)), MulF(y0, y0)), MulF(z0, z0)),
                           Gradient3(LatticeHash3(i, j, k), x0, y0, z0));
    const VecF n1 = Corner(SubF(SubF(SubF(radius, MulF(x1, x1)), MulF(y1, y1)), MulF(z1, z1)),
                           Gradient3(LatticeHash3(AddI(i, AndI(i1, unit)), AddI(j, AndI(j1, unit)),
                                                  AddI(k, AndI(k1, unit))),
                                     x1, y1, z1));
    const VecF n2 = Corner(SubF(SubF(SubF(radius, MulF(x2, x2)), MulF(y2, y2)), MulF(z2, z2)),
                           Gradient3(LatticeHash3(AddI(i, AndI(i2, unit)), AddI(j, AndI(j2, unit)),
                                                  AddI(k, AndI(k2, unit))),
                                     x2, y2, z2));
    const VecF n3 =
        Corner(SubF(SubF(SubF(radius, MulF(x3, x3)), MulF(y3, y3)), MulF(z3, z3)),
               Gradient3(LatticeHash3(AddI(i, unit), AddI(j, unit), AddI(k, unit)), x3, y3, z3));
    return ClampUnit(MulF(SplatF(Noise3Scale), AddF(AddF(AddF(n0, n1), n2), n3)));
}

// ---- lane마다 스칼라로 하는 연산 ----

PLUME_VM_KERNEL inline VecI DivideI(VecI a, VecI b) noexcept {
    alignas(32) uint32 numerators[LaneWidth];
    alignas(32) uint32 denominators[LaneWidth];
    StoreI(numerators, a);
    StoreI(denominators, b);
    for (uint32 lane = 0; lane < LaneWidth; ++lane) {
        numerators[lane] = static_cast<uint32>(PlumeVmDivideInt(
            static_cast<int32>(numerators[lane]), static_cast<int32>(denominators[lane])));
    }

    return LoadI(numerators);
}

PLUME_VM_KERNEL inline VecI HalfToFloatI(VecI a) noexcept {
    alignas(32) uint32 values[LaneWidth];
    StoreI(values, a);
    for (uint32 lane = 0; lane < LaneWidth; ++lane) {
        values[lane] = platform::BitCast<uint32>(PlumeVmHalfToFloat(values[lane]));
    }

    return LoadI(values);
}

// ---- 연산 의미(7.12절) ----

template <PlumeVmOp Op>
PLUME_VM_KERNEL inline VecI Compute1(VecI a) noexcept {
    const VecF fa = AsF(a);
    if constexpr (Op == PlumeVmOp::Rcp) {
        return AsI(GuardedDiv(SplatF(One), fa));
    } else if constexpr (Op == PlumeVmOp::Rsq) {
        return AsI(GuardedRsq(fa));
    } else if constexpr (Op == PlumeVmOp::Sqrt) {
        return AsI(GuardedSqrt(fa));
    } else if constexpr (Op == PlumeVmOp::Neg) {
        return AsI(NegF(fa));
    } else if constexpr (Op == PlumeVmOp::Abs) {
        return AsI(AbsF(fa));
    } else if constexpr (Op == PlumeVmOp::Exp) {
        return AsI(ExpF(fa));
    } else if constexpr (Op == PlumeVmOp::Exp2) {
        return AsI(Exp2F(fa));
    } else if constexpr (Op == PlumeVmOp::Log) {
        return AsI(LogF(fa));
    } else if constexpr (Op == PlumeVmOp::Log2) {
        return AsI(Log2F(fa));
    } else if constexpr (Op == PlumeVmOp::Sin) {
        return AsI(SinF(fa));
    } else if constexpr (Op == PlumeVmOp::Cos) {
        return AsI(CosF(fa));
    } else if constexpr (Op == PlumeVmOp::Tan) {
        return AsI(TanF(fa));
    } else if constexpr (Op == PlumeVmOp::Asin) {
        return AsI(AsinF(fa));
    } else if constexpr (Op == PlumeVmOp::Acos) {
        return AsI(AcosF(fa));
    } else if constexpr (Op == PlumeVmOp::Atan) {
        return AsI(AtanF(fa));
    } else if constexpr (Op == PlumeVmOp::Ceil) {
        return AsI(CeilF(fa));
    } else if constexpr (Op == PlumeVmOp::Floor) {
        return AsI(FloorF(fa));
    } else if constexpr (Op == PlumeVmOp::Frac) {
        return AsI(SubF(fa, FloorF(fa)));
    } else if constexpr (Op == PlumeVmOp::Trunc) {
        return AsI(TruncF(fa));
    } else if constexpr (Op == PlumeVmOp::Round) {
        return AsI(RoundF(fa));
    } else if constexpr (Op == PlumeVmOp::Sign) {
        const VecF positive = MaskF(CmpLtF(SplatF(0.0f), fa), SplatF(One));
        const VecF negative = MaskF(CmpLtF(fa, SplatF(0.0f)), SplatF(-One));
        return OrI(AsI(positive), AsI(negative));
    } else if constexpr (Op == PlumeVmOp::Noise) {
        return AsI(Noise1F(fa));
    } else if constexpr (Op == PlumeVmOp::AbsI) {
        const VecI sign = ShrAI<31>(a);
        return SubI(XorI(a, sign), sign);
    } else if constexpr (Op == PlumeVmOp::NegI) {
        return SubI(SplatI(0), a);
    } else if constexpr (Op == PlumeVmOp::SignI) {
        return OrI(AndI(CmpGtI(a, SplatI(0)), SplatI(1)), CmpLtI(a, SplatI(0)));
    } else if constexpr (Op == PlumeVmOp::BitNot || Op == PlumeVmOp::LogicNot) {
        return NotI(a);
    } else if constexpr (Op == PlumeVmOp::F2I) {
        return FloatToInt(fa);
    } else if constexpr (Op == PlumeVmOp::I2F) {
        return AsI(CvtIF(a));
    } else if constexpr (Op == PlumeVmOp::F2B) {
        return CmpLtF(SplatF(0.0f), fa);
    } else if constexpr (Op == PlumeVmOp::I2B) {
        return CmpGtI(a, SplatI(0));
    } else if constexpr (Op == PlumeVmOp::B2F) {
        return AndI(a, AsI(SplatF(One)));
    } else if constexpr (Op == PlumeVmOp::B2I) {
        return AndI(a, SplatI(1));
    } else if constexpr (Op == PlumeVmOp::HalfToFloat) {
        return HalfToFloatI(a);
    } else {
        static_assert(Op == PlumeVmOp::Fasi || Op == PlumeVmOp::Iasf);
        return a;
    }
}

template <PlumeVmOp Op>
PLUME_VM_KERNEL inline VecI Compute2(VecI a, VecI b) noexcept {
    const VecF fa = AsF(a);
    const VecF fb = AsF(b);
    if constexpr (Op == PlumeVmOp::Add) {
        return AsI(AddF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Sub) {
        return AsI(SubF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Mul) {
        return AsI(MulF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Div) {
        return AsI(GuardedDiv(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Atan2) {
        return AsI(Atan2F(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Fmod) {
        return AsI(Fmod(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Min) {
        return AsI(MinF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Max) {
        return AsI(MaxF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Pow) {
        return AsI(PowF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::Step) {
        return AndI(CmpLeF(fa, fb), AsI(SplatF(One)));
    } else if constexpr (Op == PlumeVmOp::CmpLt) {
        return CmpLtF(fa, fb);
    } else if constexpr (Op == PlumeVmOp::CmpLe) {
        return CmpLeF(fa, fb);
    } else if constexpr (Op == PlumeVmOp::CmpGt) {
        return CmpLtF(fb, fa);
    } else if constexpr (Op == PlumeVmOp::CmpGe) {
        return CmpLeF(fb, fa);
    } else if constexpr (Op == PlumeVmOp::CmpEq) {
        return CmpEqF(fa, fb);
    } else if constexpr (Op == PlumeVmOp::CmpNeq) {
        return NotI(CmpEqF(fa, fb));
    } else if constexpr (Op == PlumeVmOp::AddI) {
        return AddI(a, b);
    } else if constexpr (Op == PlumeVmOp::SubI) {
        return SubI(a, b);
    } else if constexpr (Op == PlumeVmOp::MulI) {
        return MulI(a, b);
    } else if constexpr (Op == PlumeVmOp::DivI) {
        return DivideI(a, b);
    } else if constexpr (Op == PlumeVmOp::MinI) {
        return MinI(a, b);
    } else if constexpr (Op == PlumeVmOp::MaxI) {
        return MaxI(a, b);
    } else if constexpr (Op == PlumeVmOp::CmpLtI) {
        return CmpLtI(a, b);
    } else if constexpr (Op == PlumeVmOp::CmpLeI) {
        return NotI(CmpLtI(b, a));
    } else if constexpr (Op == PlumeVmOp::CmpGtI) {
        return CmpLtI(b, a);
    } else if constexpr (Op == PlumeVmOp::CmpGeI) {
        return NotI(CmpLtI(a, b));
    } else if constexpr (Op == PlumeVmOp::CmpEqI) {
        return CmpEqI(a, b);
    } else if constexpr (Op == PlumeVmOp::CmpNeqI) {
        return NotI(CmpEqI(a, b));
    } else if constexpr (Op == PlumeVmOp::BitAnd || Op == PlumeVmOp::LogicAnd) {
        return AndI(a, b);
    } else if constexpr (Op == PlumeVmOp::BitOr || Op == PlumeVmOp::LogicOr) {
        return OrI(a, b);
    } else if constexpr (Op == PlumeVmOp::BitXor || Op == PlumeVmOp::LogicXor) {
        return XorI(a, b);
    } else if constexpr (Op == PlumeVmOp::BitLShift) {
        return ShlVarI(a, AndI(b, SplatI(31)));
    } else if constexpr (Op == PlumeVmOp::BitRShift) {
        return ShrAVarI(a, AndI(b, SplatI(31)));
    } else {
        static_assert(Op == PlumeVmOp::Noise2D);
        return AsI(Noise2F(fa, fb));
    }
}

template <PlumeVmOp Op>
PLUME_VM_KERNEL inline VecI Compute3(VecI a, VecI b, VecI c) noexcept {
    const VecF fa = AsF(a);
    const VecF fb = AsF(b);
    const VecF fc = AsF(c);
    if constexpr (Op == PlumeVmOp::Mad) {
        return AsI(AddF(MulF(fa, fb), fc));
    } else if constexpr (Op == PlumeVmOp::Lerp) {
        return AsI(AddF(MulF(fb, fc), MulF(fa, SubF(SplatF(One), fc))));
    } else if constexpr (Op == PlumeVmOp::Clamp) {
        return AsI(MinF(MaxF(fa, fb), fc));
    } else if constexpr (Op == PlumeVmOp::Select) {
        return Select(a, b, c);
    } else if constexpr (Op == PlumeVmOp::ClampI) {
        return MinI(MaxI(a, b), c);
    } else {
        static_assert(Op == PlumeVmOp::Noise3D);
        return AsI(Noise3F(fa, fb, fc));
    }
}

// ---- NaN bit(7.13절) ----

// lane 연산 결과의 NaN bit를 x64와 같게 한다. NaN이 있는 묶음만 lane마다 스칼라 식(NaN 규칙이 x64와
// 같다)으로 다시 구한다. 위 kernel은 계산이 만든 NaN의 bit를 읽지 않으므로(bit를 읽는 값은
// 입력이거나 비교로 NaN을 거른 값) NaN이 아닌 lane은 이미 같다.
template <PlumeVmOp Op>
PLUME_VM_KERNEL inline VecI KeepX64NaN(VecI result, VecI a, VecI b, VecI c) noexcept {
    if constexpr (PlumeVmComputesFloat(Op)) {
        if (HasForeignNaN(AsF(result))) [[unlikely]] {
            alignas(32) uint32 lanesA[LaneWidth];
            alignas(32) uint32 lanesB[LaneWidth];
            alignas(32) uint32 lanesC[LaneWidth];
            StoreI(lanesA, a);
            StoreI(lanesB, b);
            StoreI(lanesC, c);
            for (uint32 lane = 0; lane < LaneWidth; ++lane) {
                lanesA[lane] = PlumeVmComputeScalar(Op, lanesA[lane], lanesB[lane], lanesC[lane]);
            }

            return LoadI(lanesA);
        }
    }

    return result;
}

// ---- 명령 실행 ----

PLUME_VM_KERNEL inline uint32 Step(uint16 word) noexcept {
    return PlumeVmIsConstant(word) ? 0u : LaneWidth;
}

template <PlumeVmOp Op>
PLUME_VM_KERNEL void Run1(const PlumeVmChunkContext& context, const uint16* words) noexcept {
    const uint32* a = PlumeVmOperand(context, words[0]);
    const uint32 stepA = Step(words[0]);
    uint32* out = PlumeVmRegister(context, words[1]);
    for (uint32 row = 0; row < context.laneRows; row += LaneWidth) {
        const VecI valueA = LoadI(a);
        StoreI(out + row, KeepX64NaN<Op>(Compute1<Op>(valueA), valueA, valueA, valueA));
        a += stepA;
    }
}

template <PlumeVmOp Op>
PLUME_VM_KERNEL void Run2(const PlumeVmChunkContext& context, const uint16* words) noexcept {
    const uint32* a = PlumeVmOperand(context, words[0]);
    const uint32* b = PlumeVmOperand(context, words[1]);
    const uint32 stepA = Step(words[0]);
    const uint32 stepB = Step(words[1]);
    uint32* out = PlumeVmRegister(context, words[2]);
    for (uint32 row = 0; row < context.laneRows; row += LaneWidth) {
        const VecI valueA = LoadI(a);
        const VecI valueB = LoadI(b);
        StoreI(out + row, KeepX64NaN<Op>(Compute2<Op>(valueA, valueB), valueA, valueB, valueB));
        a += stepA;
        b += stepB;
    }
}

template <PlumeVmOp Op>
PLUME_VM_KERNEL void Run3(const PlumeVmChunkContext& context, const uint16* words) noexcept {
    const uint32* a = PlumeVmOperand(context, words[0]);
    const uint32* b = PlumeVmOperand(context, words[1]);
    const uint32* c = PlumeVmOperand(context, words[2]);
    const uint32 stepA = Step(words[0]);
    const uint32 stepB = Step(words[1]);
    const uint32 stepC = Step(words[2]);
    uint32* out = PlumeVmRegister(context, words[3]);
    for (uint32 row = 0; row < context.laneRows; row += LaneWidth) {
        const VecI valueA = LoadI(a);
        const VecI valueB = LoadI(b);
        const VecI valueC = LoadI(c);
        StoreI(out + row,
               KeepX64NaN<Op>(Compute3<Op>(valueA, valueB, valueC), valueA, valueB, valueC));
        a += stepA;
        b += stepB;
        c += stepC;
    }
}

// random(a) = Rand01 × a, randomi(a) = f2i(Rand01 × i2f(a)). site는 명령의 code word 번호다.
template <bool Integer>
PLUME_VM_KERNEL void RunRandom(const PlumeVmChunkContext& context, const uint16* words,
                               uint32 site) noexcept {
    const uint32* a = PlumeVmOperand(context, words[0]);
    const uint32 stepA = Step(words[0]);
    uint32* out = PlumeVmRegister(context, words[1]);
    const VecI seedHash = SplatI(context.seedHash);
    const VecI siteVector = SplatI(site);
    const VecI lanes = IotaI();
    for (uint32 row = 0; row < context.laneRows; row += LaneWidth) {
        const VecI rowVector = AddI(SplatI(static_cast<uint32>(context.chunkStart) + row), lanes);
        const VecF random = Random01(seedHash, rowVector, siteVector);
        const VecI value = LoadI(a);
        if constexpr (Integer) {
            StoreI(out + row, FloatToInt(MulF(random, CvtIF(value))));
        } else {
            const VecI factor = AsI(random);
            StoreI(out + row,
                   KeepX64NaN<PlumeVmOp::Mul>(AsI(MulF(random, AsF(value))), factor, value, value));
        }

        a += stepA;
    }
}

PLUME_VM_KERNEL ErrorCode RunChunk(PlumeVmChunkContext& context) noexcept {
    for (const uint32 offset : context.instructions) {
        const uint16* words = context.code + offset + 1;
        switch (static_cast<PlumeVmOp>(context.code[offset])) {
        case PlumeVmOp::Done:
            return ErrorCode::None;
        case PlumeVmOp::Add:
            Run2<PlumeVmOp::Add>(context, words);
            break;
        case PlumeVmOp::Sub:
            Run2<PlumeVmOp::Sub>(context, words);
            break;
        case PlumeVmOp::Mul:
            Run2<PlumeVmOp::Mul>(context, words);
            break;
        case PlumeVmOp::Div:
            Run2<PlumeVmOp::Div>(context, words);
            break;
        case PlumeVmOp::Mad:
            Run3<PlumeVmOp::Mad>(context, words);
            break;
        case PlumeVmOp::Lerp:
            Run3<PlumeVmOp::Lerp>(context, words);
            break;
        case PlumeVmOp::Rcp:
            Run1<PlumeVmOp::Rcp>(context, words);
            break;
        case PlumeVmOp::Rsq:
            Run1<PlumeVmOp::Rsq>(context, words);
            break;
        case PlumeVmOp::Sqrt:
            Run1<PlumeVmOp::Sqrt>(context, words);
            break;
        case PlumeVmOp::Neg:
            Run1<PlumeVmOp::Neg>(context, words);
            break;
        case PlumeVmOp::Abs:
            Run1<PlumeVmOp::Abs>(context, words);
            break;
        case PlumeVmOp::Exp:
            Run1<PlumeVmOp::Exp>(context, words);
            break;
        case PlumeVmOp::Exp2:
            Run1<PlumeVmOp::Exp2>(context, words);
            break;
        case PlumeVmOp::Log:
            Run1<PlumeVmOp::Log>(context, words);
            break;
        case PlumeVmOp::Log2:
            Run1<PlumeVmOp::Log2>(context, words);
            break;
        case PlumeVmOp::Sin:
            Run1<PlumeVmOp::Sin>(context, words);
            break;
        case PlumeVmOp::Cos:
            Run1<PlumeVmOp::Cos>(context, words);
            break;
        case PlumeVmOp::Tan:
            Run1<PlumeVmOp::Tan>(context, words);
            break;
        case PlumeVmOp::Asin:
            Run1<PlumeVmOp::Asin>(context, words);
            break;
        case PlumeVmOp::Acos:
            Run1<PlumeVmOp::Acos>(context, words);
            break;
        case PlumeVmOp::Atan:
            Run1<PlumeVmOp::Atan>(context, words);
            break;
        case PlumeVmOp::Atan2:
            Run2<PlumeVmOp::Atan2>(context, words);
            break;
        case PlumeVmOp::Ceil:
            Run1<PlumeVmOp::Ceil>(context, words);
            break;
        case PlumeVmOp::Floor:
            Run1<PlumeVmOp::Floor>(context, words);
            break;
        case PlumeVmOp::Fmod:
            Run2<PlumeVmOp::Fmod>(context, words);
            break;
        case PlumeVmOp::Frac:
            Run1<PlumeVmOp::Frac>(context, words);
            break;
        case PlumeVmOp::Trunc:
            Run1<PlumeVmOp::Trunc>(context, words);
            break;
        case PlumeVmOp::Clamp:
            Run3<PlumeVmOp::Clamp>(context, words);
            break;
        case PlumeVmOp::Min:
            Run2<PlumeVmOp::Min>(context, words);
            break;
        case PlumeVmOp::Max:
            Run2<PlumeVmOp::Max>(context, words);
            break;
        case PlumeVmOp::Pow:
            Run2<PlumeVmOp::Pow>(context, words);
            break;
        case PlumeVmOp::Round:
            Run1<PlumeVmOp::Round>(context, words);
            break;
        case PlumeVmOp::Sign:
            Run1<PlumeVmOp::Sign>(context, words);
            break;
        case PlumeVmOp::Step:
            Run2<PlumeVmOp::Step>(context, words);
            break;
        case PlumeVmOp::Random:
            RunRandom<false>(context, words, offset);
            break;
        case PlumeVmOp::Noise:
            Run1<PlumeVmOp::Noise>(context, words);
            break;
        case PlumeVmOp::CmpLt:
            Run2<PlumeVmOp::CmpLt>(context, words);
            break;
        case PlumeVmOp::CmpLe:
            Run2<PlumeVmOp::CmpLe>(context, words);
            break;
        case PlumeVmOp::CmpGt:
            Run2<PlumeVmOp::CmpGt>(context, words);
            break;
        case PlumeVmOp::CmpGe:
            Run2<PlumeVmOp::CmpGe>(context, words);
            break;
        case PlumeVmOp::CmpEq:
            Run2<PlumeVmOp::CmpEq>(context, words);
            break;
        case PlumeVmOp::CmpNeq:
            Run2<PlumeVmOp::CmpNeq>(context, words);
            break;
        case PlumeVmOp::Select:
            Run3<PlumeVmOp::Select>(context, words);
            break;
        case PlumeVmOp::AddI:
            Run2<PlumeVmOp::AddI>(context, words);
            break;
        case PlumeVmOp::SubI:
            Run2<PlumeVmOp::SubI>(context, words);
            break;
        case PlumeVmOp::MulI:
            Run2<PlumeVmOp::MulI>(context, words);
            break;
        case PlumeVmOp::DivI:
            Run2<PlumeVmOp::DivI>(context, words);
            break;
        case PlumeVmOp::ClampI:
            Run3<PlumeVmOp::ClampI>(context, words);
            break;
        case PlumeVmOp::MinI:
            Run2<PlumeVmOp::MinI>(context, words);
            break;
        case PlumeVmOp::MaxI:
            Run2<PlumeVmOp::MaxI>(context, words);
            break;
        case PlumeVmOp::AbsI:
            Run1<PlumeVmOp::AbsI>(context, words);
            break;
        case PlumeVmOp::NegI:
            Run1<PlumeVmOp::NegI>(context, words);
            break;
        case PlumeVmOp::SignI:
            Run1<PlumeVmOp::SignI>(context, words);
            break;
        case PlumeVmOp::RandomI:
            RunRandom<true>(context, words, offset);
            break;
        case PlumeVmOp::CmpLtI:
            Run2<PlumeVmOp::CmpLtI>(context, words);
            break;
        case PlumeVmOp::CmpLeI:
            Run2<PlumeVmOp::CmpLeI>(context, words);
            break;
        case PlumeVmOp::CmpGtI:
            Run2<PlumeVmOp::CmpGtI>(context, words);
            break;
        case PlumeVmOp::CmpGeI:
            Run2<PlumeVmOp::CmpGeI>(context, words);
            break;
        case PlumeVmOp::CmpEqI:
            Run2<PlumeVmOp::CmpEqI>(context, words);
            break;
        case PlumeVmOp::CmpNeqI:
            Run2<PlumeVmOp::CmpNeqI>(context, words);
            break;
        case PlumeVmOp::BitAnd:
            Run2<PlumeVmOp::BitAnd>(context, words);
            break;
        case PlumeVmOp::BitOr:
            Run2<PlumeVmOp::BitOr>(context, words);
            break;
        case PlumeVmOp::BitXor:
            Run2<PlumeVmOp::BitXor>(context, words);
            break;
        case PlumeVmOp::BitNot:
            Run1<PlumeVmOp::BitNot>(context, words);
            break;
        case PlumeVmOp::BitLShift:
            Run2<PlumeVmOp::BitLShift>(context, words);
            break;
        case PlumeVmOp::BitRShift:
            Run2<PlumeVmOp::BitRShift>(context, words);
            break;
        case PlumeVmOp::LogicAnd:
            Run2<PlumeVmOp::LogicAnd>(context, words);
            break;
        case PlumeVmOp::LogicOr:
            Run2<PlumeVmOp::LogicOr>(context, words);
            break;
        case PlumeVmOp::LogicXor:
            Run2<PlumeVmOp::LogicXor>(context, words);
            break;
        case PlumeVmOp::LogicNot:
            Run1<PlumeVmOp::LogicNot>(context, words);
            break;
        case PlumeVmOp::F2I:
            Run1<PlumeVmOp::F2I>(context, words);
            break;
        case PlumeVmOp::I2F:
            Run1<PlumeVmOp::I2F>(context, words);
            break;
        case PlumeVmOp::F2B:
            Run1<PlumeVmOp::F2B>(context, words);
            break;
        case PlumeVmOp::B2F:
            Run1<PlumeVmOp::B2F>(context, words);
            break;
        case PlumeVmOp::I2B:
            Run1<PlumeVmOp::I2B>(context, words);
            break;
        case PlumeVmOp::B2I:
            Run1<PlumeVmOp::B2I>(context, words);
            break;
        case PlumeVmOp::Noise2D:
            Run2<PlumeVmOp::Noise2D>(context, words);
            break;
        case PlumeVmOp::Noise3D:
            Run3<PlumeVmOp::Noise3D>(context, words);
            break;
        case PlumeVmOp::HalfToFloat:
            Run1<PlumeVmOp::HalfToFloat>(context, words);
            break;
        case PlumeVmOp::Fasi:
            Run1<PlumeVmOp::Fasi>(context, words);
            break;
        case PlumeVmOp::Iasf:
            Run1<PlumeVmOp::Iasf>(context, words);
            break;
        default:
            if (const ErrorCode error = RunPlumeVmSharedOp(context, offset);
                error != ErrorCode::None) {
                return error;
            }

            break;
        }
    }

    return ErrorCode::None;
}

} // namespace rocks::detail::PLUME_VM_NAMESPACE

namespace rocks::detail {

ErrorCode PLUME_VM_ENTRY(PlumeVmChunkContext& context) noexcept {
    return PLUME_VM_NAMESPACE::RunChunk(context);
}

} // namespace rocks::detail
