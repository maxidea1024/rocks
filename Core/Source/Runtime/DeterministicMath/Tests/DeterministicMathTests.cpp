#include "DeterministicMathReference.generated.h"

#include <DeterministicMath/Private/SrgbTables.generated.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <stdio.h>

using namespace rocks;
namespace deterministic_math_tests_file {

using namespace rocks::deterministic;
using platform::BitCast;

// 결정적 수학의 특수값·정확한 경우·정확도(생성한 고정밀 기준값 대비)·sRGB 표의 정확성을 본다. 결과
// 비트 고정은 DeterministicMath_GoldenDigest가 맡는다(Version과 함께 바뀌어야 한다).
namespace {

constexpr uint64 CanonicalNaN = 0x7FF8000000000000ull;
constexpr uint64 SignBit = 0x8000000000000000ull;

uint64 Bits(double value) noexcept {
    return BitCast<uint64>(value);
}

// 두 유한 double 사이의 ulp 거리다(부호가 다르면 0을 사이에 둔 거리의 합).
uint64 UlpDistance(double left, double right) noexcept {
    const uint64 a = Bits(left);
    const uint64 b = Bits(right);
    if ((a ^ b) & SignBit) {
        return (a & ~SignBit) + (b & ~SignBit);
    }

    return a > b ? a - b : b - a;
}

// 64-bit FNV-1a: 출력 비트 열의 고정용 digest.
uint64 Fnv(uint64 hash, uint64 value) noexcept {
    for (int index = 0; index < 8; ++index) {
        hash ^= (value >> (8 * index)) & 0xFF;
        hash *= 0x100000001B3ull;
    }

    return hash;
}

double Double(uint64 bits) noexcept {
    return BitCast<double>(bits);
}

// 기준값 표 하나를 검사하고 최대 ulp 거리를 돌려준다.
template <usize Count, class Function>
uint64 CheckReference(const char* name, const reference::ReferenceCase (&cases)[Count],
                      uint64 bound, Function function) noexcept {
    uint64 worst = 0;
    for (const reference::ReferenceCase& item : cases) {
        const double actual = function(Double(item.input), Double(item.second));
        const uint64 distance = UlpDistance(actual, Double(item.expected));
        if (distance > bound) {
            printf("%s(%.17g, %.17g) = %.17g, expected %.17g (%llu ulp)\n", name,
                   Double(item.input), Double(item.second), actual, Double(item.expected),
                   static_cast<unsigned long long>(distance));
            CHECK(distance <= bound);
        }

        worst = distance > worst ? distance : worst;
    }

    printf("%s: %llu cases, worst %llu ulp (bound %llu)\n", name,
           static_cast<unsigned long long>(Count), static_cast<unsigned long long>(worst),
           static_cast<unsigned long long>(bound));
    return worst;
}

// 결과가 비정규 수인 Exp2 표본의 digest다. FTZ·FZ가 켜져 있으면 결과가 0이 되어 달라진다. 시작값을
// volatile로 읽어 컴파일 시점(LTO 포함) 계산을 막는다.
uint64 SubnormalDigest() noexcept {
    volatile double start = -1074.0;
    uint64 hash = 0xCBF29CE484222325ull;
    for (int step = 0; step < 64; ++step) {
        hash = Fnv(hash, Bits(Exp2(start + 0.375 * step))); // 2^-1074 … 2^-1050.4
    }

    return hash;
}

// Acos 표본의 출력 비트 digest다(DeterministicMath_AcosSpecialValuesAndDigest — Version과 함께
// 고정).
constexpr uint64 AcosDigestValue = 0x9D39856476F69144ull;

// Cos·Atan 표본의 출력 비트 digest다(DeterministicMath_CosAtanSpecialValuesAndDigest — Version과
// 함께 고정).
constexpr uint64 CosAtanDigestValue = 0x293DFB860FEF60FBull;

// Atan2 표본의 출력 비트 digest다(DeterministicMath_Atan2SpecialValuesAndDigest — Version과 함께
// 고정).
constexpr uint64 Atan2DigestValue = 0xB37AD78F444CE3E3ull;

// 머티리얼 해석기 함수 아홉의 출력 비트
// digest다(DeterministicMath_MaterialFunctionsSpecialValuesAndDigest — Version과 함께 고정).
constexpr uint64 MaterialFunctionsDigestValue = 0x72B3C7BC4DEF78E7ull;

// 기본 환경에서의 SubnormalDigest 값이다(Version과 함께 고정 — 비정규 결과 비트도 계약에 든다).
constexpr uint64 SubnormalDigestValue = 0x05879A39715B3F0Dull;

} // namespace

TEST(DeterministicMath_RoundingFunctions) {
    CHECK(Trunc(2.75) == 2.0 && Trunc(-2.75) == -2.0 && Bits(Trunc(-0.5)) == Bits(-0.0));
    CHECK(Floor(-2.25) == -3.0 && Floor(2.25) == 2.0 && Floor(-3.0) == -3.0);
    CHECK(RoundHalfEven(2.5) == 2.0 && RoundHalfEven(3.5) == 4.0 && RoundHalfEven(-2.5) == -2.0);
    CHECK(RoundHalfEven(1e300) == 1e300 && Bits(RoundHalfEven(-0.4)) == Bits(-0.0));
    CHECK(RoundHalfEven(4503599627370495.5) == 4503599627370496.0);
    CHECK(Bits(Trunc(BitCast<double>(uint64{0x7FF0000000000123}))) == CanonicalNaN);
}

TEST(DeterministicMath_ExactCasesAndSpecialValues) {
    for (int n = -1074; n <= 1023; ++n) {
        const double expected = n >= -1022 ? BitCast<double>(static_cast<uint64>(n + 1023) << 52)
                                           : BitCast<double>(uint64{1} << (n + 1074));
        if (Bits(Exp2(static_cast<double>(n))) != Bits(expected)) {
            printf("Exp2(%d) is not exact\n", n);
            CHECK(false);
            break;
        }

        if (Log2(expected) != static_cast<double>(n)) {
            printf("Log2(2^%d) is not exact\n", n);
            CHECK(false);
            break;
        }
    }

    CHECK(Exp2(-1075.0) == 0.0 && Exp2(1024.0) > 1e308 && Exp2(-1100.0) == 0.0);
    CHECK(Pow(2.0, 10.0) == 1024.0 && Pow(3.0, 3.0) == 27.0 && Pow(5.0, 0.0) == 1.0);
    // C pow처럼 지수 0과 밑 1은 NaN 입력에도 1이다.
    const double payload = BitCast<double>(uint64{0xFFF8000000000ABC});
    CHECK(Pow(payload, 0.0) == 1.0 && Pow(1.0, payload) == 1.0 && Pow(1.0, 1e300) == 1.0);
    CHECK(Bits(Pow(payload, 2.0)) == CanonicalNaN && Bits(Pow(2.0, payload)) == CanonicalNaN);
    CHECK(Bits(Pow(-1.0, 0.5)) == CanonicalNaN && Bits(Pow(-1e300 * 1e300, 2.0)) == CanonicalNaN);
    CHECK(Bits(Pow(0.0, 2.0)) == Bits(0.0) && Bits(Pow(-0.0, 3.0)) == Bits(0.0));
    CHECK(Pow(0.0, -1.0) > 1e308 && Pow(-0.0, -3.0) > 1e308);
    CHECK(Pow(1e300 * 1e300, 2.0) > 1e308 && Bits(Pow(1e300 * 1e300, -2.0)) == Bits(0.0));
    const double infinity = 1e300 * 1e300;
    CHECK(Pow(2.0, infinity) > 1e308 && Pow(0.5, infinity) == 0.0 && Pow(2.0, -infinity) == 0.0);
    CHECK(Pow(0.5, -infinity) > 1e308 && Pow(10.0, 400.0) > 1e308 && Pow(10.0, -400.0) == 0.0);
    CHECK(Bits(Log2(-1.0)) == CanonicalNaN && Log2(0.0) < -1e308 && Log2(infinity) > 1e308);
    // 입력 NaN의 payload와 무관하게 고정 NaN이다.
    CHECK(Bits(Exp2(payload)) == CanonicalNaN && Bits(SinPi(payload)) == CanonicalNaN);
    CHECK(Bits(CosPi(infinity)) == CanonicalNaN && Bits(Sinc(payload)) == CanonicalNaN);
    // sin(πx)·cos(πx)의 정수·반정수와 0의 부호(IEEE 754-2019: sinPi(±n) = ±0, cosPi(n + ½) = +0).
    CHECK(SinPi(0.5) == 1.0 && SinPi(1.5) == -1.0 && SinPi(-0.5) == -1.0);
    CHECK(Bits(SinPi(0.0)) == Bits(0.0) && Bits(SinPi(-0.0)) == Bits(-0.0));
    CHECK(Bits(SinPi(1.0)) == Bits(0.0) && Bits(SinPi(3.0)) == Bits(0.0));
    CHECK(Bits(SinPi(-1.0)) == Bits(-0.0) && Bits(SinPi(-2.0)) == Bits(-0.0));
    CHECK(Bits(SinPi(4503599627370496.0)) == Bits(0.0) &&
          Bits(SinPi(-4503599627370496.0)) == Bits(-0.0));
    CHECK(CosPi(0.0) == 1.0 && CosPi(1.0) == -1.0 && CosPi(2.0) == 1.0 && CosPi(-3.0) == -1.0);
    CHECK(Bits(CosPi(0.5)) == Bits(0.0) && Bits(CosPi(-0.5)) == Bits(0.0) &&
          Bits(CosPi(1.5)) == Bits(0.0));
    CHECK(CosPi(4503599627370497.0) == -1.0 && CosPi(9007199254740994.0) == 1.0);
    // Lanczos: 중심 1, 지지 경계와 그 밖 0, 비트 단위로 대칭.
    CHECK(Sinc(0.0) == 1.0 && Lanczos(0.0, 3) == 1.0 && Lanczos(3.0, 3) == 0.0 &&
          Lanczos(-3.5, 3) == 0.0);
    const double symmetric[] = {0.75, 1.0, 1.5, 2.25, 2.9990459354349017};
    for (double x : symmetric) {
        CHECK(Bits(Lanczos(x, 3)) == Bits(Lanczos(-x, 3)));
    }

    CHECK(Bits(Lanczos(1.0, 3)) == Bits(0.0) && Bits(Lanczos(2.0, 2)) == Bits(0.0));
    CHECK(Bits(Lanczos(0.5, 0)) == CanonicalNaN);
}

// 한 번에 구한 것이 따로 부른 것과 bit까지 같다: 특수값, 4분면의 경계 둘레, 흩어진 값.
TEST(DeterministicMath_SinCosPiMatchesBoth) {
    const auto check = [](double x) {
        const SinCos both = SinCosPi(x);
        CHECK(Bits(both.sine) == Bits(SinPi(x)) && Bits(both.cosine) == Bits(CosPi(x)));
    };
    const double infinity = 1e300 * 1e300;
    const double special[] = {0.0,   1e-320,   4503599627370495.5,  4503599627370497.0,
                              1e300, infinity, infinity - infinity, 2251799813685247.75,
                              5e-324};
    for (const double x : special) {
        check(x);
        check(-x);
    }

    for (int eighth = -40; eighth <= 40; ++eighth) {
        const double x = eighth * 0.125;
        check(x);
        check(x + 1e-13);
        check(x - 1e-13);
    }

    uint64 state = 1;
    for (int index = 0; index < 20000; ++index) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        const double unit = static_cast<double>(state >> 32) / 4294967296.0;
        check(unit * 2.0);
        check((unit - 0.5) * 3000.0);
    }
}

TEST(DeterministicMath_AccuracyAgainstReferenceTables) {
    // 기준값은 400비트 고정소수점으로 계산해 가장 가까운 double로 반올림한
    // 값이다(MathReference.cs). 상한은 헤더와 CoreDataFoundations.ko.md 2.2절에 적은 값이다.
    CheckReference("Exp2", reference::Exp2Reference, 1, [](double x, double) { return Exp2(x); });
    CheckReference("Log2", reference::Log2Reference, 1, [](double x, double) { return Log2(x); });
    CheckReference("Pow", reference::PowReference, 2, [](double x, double y) { return Pow(x, y); });
    CheckReference("SinPi", reference::SinPiReference, 2,
                   [](double x, double) { return SinPi(x); });
    CheckReference("CosPi", reference::CosPiReference, 2,
                   [](double x, double) { return CosPi(x); });
    CheckReference("SrgbToLinear", reference::SrgbToLinearReference, 2,
                   [](double x, double) { return SrgbToLinear(x); });
    CheckReference("LinearToSrgb", reference::LinearToSrgbReference, 2,
                   [](double x, double) { return LinearToSrgb(x); });
    CheckReference("Gamma22ToLinear", reference::Gamma22Reference, 2,
                   [](double x, double) { return Gamma22ToLinear(x); });
    CheckReference("Acos", reference::AcosReference, 1, [](double x, double) { return Acos(x); });
    CheckReference("Cos", reference::CosReference, 2, [](double x, double) { return Cos(x); });
    CheckReference("Atan", reference::AtanReference, 2, [](double x, double) { return Atan(x); });
    CheckReference("Atan2", reference::Atan2Reference, 2,
                   [](double y, double x) { return Atan2(y, x); });
}

// Acos의 끝점·특수값·단조성과 결과 비트 고정(Docs/Design/CoreDataFoundations.ko.md 2.2절 —
// MikkTSpace 패치·가중 법선이 쓴다). 기존 함수의 digest(DeterministicMath_GoldenDigest)와 따로
// 고정한다.
TEST(DeterministicMath_AcosSpecialValuesAndDigest) {
    constexpr uint64 HalfPiBits = 0x3FF921FB54442D18ull;
    constexpr uint64 PiBits = 0x400921FB54442D18ull;
    CHECK(Bits(Acos(1.0)) == Bits(0.0) && Bits(Acos(-1.0)) == PiBits);
    CHECK(Bits(Acos(0.0)) == HalfPiBits && Bits(Acos(-0.0)) == HalfPiBits);
    const double payload = BitCast<double>(uint64{0xFFF8000000000ABC});
    const double infinity = 1e300 * 1e300;
    CHECK(Bits(Acos(payload)) == CanonicalNaN && Bits(Acos(infinity)) == CanonicalNaN);
    CHECK(Bits(Acos(-infinity)) == CanonicalNaN);
    CHECK(Bits(Acos(BitCast<double>(uint64{0x3FF0000000000001}))) == CanonicalNaN);
    CHECK(Bits(Acos(BitCast<double>(uint64{0xBFF0000000000001}))) == CanonicalNaN);
    // 1 바로 아래·−1 바로 위(√ 보정 경로의 가장 작은 z = 2^−54)와 비정규 입력.
    CHECK(Acos(BitCast<double>(uint64{0x3FEFFFFFFFFFFFFF})) > 0.0);
    CHECK(Acos(BitCast<double>(uint64{0xBFEFFFFFFFFFFFFF})) < BitCast<double>(PiBits));
    CHECK(Bits(Acos(BitCast<double>(uint64{1}))) == HalfPiBits);

    // [−1, 1]을 고르게 훑으면 단조 감소한다(분기 경계 ±½ 포함).
    double previous = Acos(-1.0);
    for (int step = 1; step <= 4096; ++step) {
        const double x = -1.0 + static_cast<double>(step) / 2048.0;
        const double value = Acos(x);
        CHECK(value <= previous);
        previous = value;
    }

    uint64 hash = 0xCBF29CE484222325ull;
    uint32 state = 2027;
    for (int sample = 0; sample < 4096; ++sample) {
        state = state * 1664525u + 1013904223u;
        const double x = static_cast<double>(state) / 2147483648.0 - 1.0; // [−1, 1)
        hash = Fnv(hash, Bits(Acos(x)));
        hash = Fnv(hash, Bits(Acos(x * 1e-6)));
        hash = Fnv(hash, Bits(Acos(1.0 - (x + 1.0) * 1e-9)));
    }

    // 결과 비트가 바뀌면(Version을 올려야 하는 변경) 이 값과 Version을 함께 갱신한다.
    printf("DeterministicMath Acos digest (Version %u): 0x%016llX\n", Version,
           static_cast<unsigned long long>(hash));
    CHECK(Version == 1);
    CHECK(hash == AcosDigestValue);
}

// Sin(12.18 TP6): 특수값·홀함수·큰 |x|(SinPi 경로)·sin² + cos² = 1·알려진 값(2 ulp).
TEST(DeterministicMath_Sin) {
    const double payload = BitCast<double>(uint64{0xFFF8000000000ABC});
    const double infinity = 1e300 * 1e300;
    CHECK(Bits(Sin(0.0)) == Bits(0.0) && Bits(Sin(-0.0)) == (Bits(0.0) | SignBit));
    CHECK(Bits(Sin(payload)) == CanonicalNaN && Bits(Sin(infinity)) == CanonicalNaN &&
          Bits(Sin(-infinity)) == CanonicalNaN);
    const double samples[] = {1e-300,   0.002,
                              0.1,      0.5235987755982988,
                              1.0,      1.5707963267948966,
                              2.5,      3.141592653589793,
                              4.0,      100.0,
                              12345.678};
    for (double x : samples) {
        CHECK(Bits(Sin(-x)) == (Bits(Sin(x)) ^ SignBit));
        const double sine = Sin(x);
        const double cosine = Cos(x);
        const double unit = sine * sine + cosine * cosine;
        CHECK(unit > 1.0 - 4e-16 && unit < 1.0 + 4e-16);
    }

    // sin(π/6) = 0.5(π/6의 double 오차만큼 — 2 ulp 안), sin(1e-300) = 1e-300.
    const double half = Sin(0.5235987755982988);
    CHECK(half > 0.5 - 2.3e-16 && half < 0.5 + 2.3e-16);
    CHECK(Bits(Sin(1e-300)) == Bits(1e-300));
    const double bigs[] = {1647101.0, 1e7, 1e300};
    for (double big : bigs) {
        CHECK(Bits(Sin(big)) == Bits(SinPi(big / 3.141592653589793)));
    }
}

// Cos·Atan의 특수값·대칭·단조성과 결과 비트 고정(Docs/Design/CoreDataFoundations.ko.md 2.2절 —
// 커브 쿠킹 평가, CurveData D22). 기존 digest와 따로 고정한다(기존 함수의 비트는 그대로다).
TEST(DeterministicMath_CosAtanSpecialValuesAndDigest) {
    constexpr uint64 HalfPiBits = 0x3FF921FB54442D18ull;
    const double payload = BitCast<double>(uint64{0xFFF8000000000ABC});
    const double infinity = 1e300 * 1e300;
    CHECK(Bits(Cos(0.0)) == Bits(1.0) && Bits(Cos(-0.0)) == Bits(1.0));
    CHECK(Bits(Cos(payload)) == CanonicalNaN && Bits(Cos(infinity)) == CanonicalNaN &&
          Bits(Cos(-infinity)) == CanonicalNaN);
    CHECK(Bits(Atan(0.0)) == Bits(0.0) && Bits(Atan(-0.0)) == (Bits(0.0) | SignBit));
    CHECK(Bits(Atan(infinity)) == HalfPiBits && Bits(Atan(-infinity)) == (HalfPiBits | SignBit));
    CHECK(Bits(Atan(payload)) == CanonicalNaN);
    // 큰 |x|(≥ 2^53)는 ±π/2다(1/x 나눗셈이 넘치지 않는다 — DBL_MAX 포함).
    const double largest = 1.7976931348623157e308;
    CHECK(Bits(Atan(largest)) == HalfPiBits && Bits(Atan(-largest)) == (HalfPiBits | SignBit));
    CHECK(Bits(Atan(9007199254740992.0)) == HalfPiBits && Bits(Atan(1e305)) == HalfPiBits);
    // 비정규 입력은 그대로다(atan(x)가 x로 반올림된다).
    CHECK(Bits(Atan(BitCast<double>(uint64{1}))) == 1);
    // 큰 |x|(n > 2^20): CosPi(|x|/π) — 결정적인 [−1, 1] 값(정확도는 보장하지 않는다).
    const double bigs[] = {1647101.0, 1e7, 1e300, 1.7976931348623157e308};
    for (double big : bigs) {
        CHECK(Bits(Cos(big)) == Bits(CosPi(big / 3.141592653589793)));
        CHECK(Cos(big) >= -1.0 && Cos(big) <= 1.0);
    }

    // Cos는 짝함수, Atan은 홀함수다. Atan은 단조 증가하고 1/x 분기(±1)를 지나도 이어진다.
    double previous = Atan(-1e6);
    for (int step = 1; step <= 4096; ++step) {
        const double x = -4.0 + static_cast<double>(step) / 512.0;
        CHECK(Bits(Cos(x)) == Bits(Cos(-x)));
        CHECK(Bits(Atan(-x)) == (Bits(Atan(x)) ^ SignBit));
        const double value = Atan(x);
        CHECK(value >= previous);
        previous = value;
    }

    uint64 hash = 0xCBF29CE484222325ull;
    uint32 state = 2028;
    for (int sample = 0; sample < 4096; ++sample) {
        state = state * 1664525u + 1013904223u;
        const double x = static_cast<double>(state) / 2147483648.0 - 1.0; // [−1, 1)
        hash = Fnv(hash, Bits(Cos(x * 8.0)));
        hash = Fnv(hash, Bits(Cos(x * 1e6)));
        hash = Fnv(hash, Bits(Atan(x)));
        hash = Fnv(hash, Bits(Atan(x * 1e3)));
        hash = Fnv(hash, Bits(Atan(x * 1e-6)));
    }

    // 결과 비트가 바뀌면(Version을 올려야 하는 변경) 이 값과 Version을 함께 갱신한다.
    printf("DeterministicMath Cos/Atan digest (Version %u): 0x%016llX\n", Version,
           static_cast<unsigned long long>(hash));
    CHECK(Version == 1);
    CHECK(hash == CosAtanDigestValue);
}

// Atan2의 C99 부록 F 특수값·사분면 대칭·Atan과의 일치와 결과 비트 고정(Docs/Design/
// CoreDataFoundations.ko.md 2.2절 — 텍스처 위도·경도 Cube 변환, Renderer 28.10절). 기존 digest와
// 따로 고정한다.
TEST(DeterministicMath_Atan2SpecialValuesAndDigest) {
    constexpr uint64 PiBits = 0x400921FB54442D18ull;
    constexpr uint64 HalfPiBits = 0x3FF921FB54442D18ull;
    constexpr uint64 QuarterPiBits = 0x3FE921FB54442D18ull;
    constexpr uint64 ThreeQuarterPiBits = 0x4002D97C7F3321D2ull;
    const double payload = BitCast<double>(uint64{0xFFF8000000000ABC});
    const double infinity = 1e300 * 1e300;
    // y = ±0: x > 0·+0이면 ±0, x < 0·−0이면 ±π.
    CHECK(Bits(Atan2(0.0, 1.0)) == Bits(0.0) && Bits(Atan2(-0.0, 1.0)) == SignBit);
    CHECK(Bits(Atan2(0.0, 0.0)) == Bits(0.0) && Bits(Atan2(-0.0, 0.0)) == SignBit);
    CHECK(Bits(Atan2(0.0, -1.0)) == PiBits && Bits(Atan2(-0.0, -1.0)) == (PiBits | SignBit));
    CHECK(Bits(Atan2(0.0, -0.0)) == PiBits && Bits(Atan2(-0.0, -0.0)) == (PiBits | SignBit));
    CHECK(Bits(Atan2(0.0, infinity)) == Bits(0.0) && Bits(Atan2(0.0, -infinity)) == PiBits);
    // x = ±0(y ≠ 0)은 ±π/2, y = ±Inf는 x에 따라 ±π/4·±3π/4·±π/2.
    CHECK(Bits(Atan2(2.0, 0.0)) == HalfPiBits && Bits(Atan2(-2.0, -0.0)) == (HalfPiBits | SignBit));
    CHECK(Bits(Atan2(infinity, infinity)) == QuarterPiBits &&
          Bits(Atan2(-infinity, infinity)) == (QuarterPiBits | SignBit));
    CHECK(Bits(Atan2(infinity, -infinity)) == ThreeQuarterPiBits &&
          Bits(Atan2(-infinity, -infinity)) == (ThreeQuarterPiBits | SignBit));
    CHECK(Bits(Atan2(infinity, 5.0)) == HalfPiBits &&
          Bits(Atan2(-infinity, -5.0)) == (HalfPiBits | SignBit));
    // x = ±Inf(y 유한)는 ±0·±π.
    CHECK(Bits(Atan2(3.0, infinity)) == Bits(0.0) && Bits(Atan2(-3.0, infinity)) == SignBit);
    CHECK(Bits(Atan2(3.0, -infinity)) == PiBits &&
          Bits(Atan2(-3.0, -infinity)) == (PiBits | SignBit));
    CHECK(Bits(Atan2(payload, 1.0)) == CanonicalNaN && Bits(Atan2(1.0, payload)) == CanonicalNaN);
    CHECK(Bits(Atan2(1.0, 1.0)) == QuarterPiBits && Bits(Atan2(1.0, -1.0)) == ThreeQuarterPiBits);
    // 큰·작은 크기는 나누기 전에 옮긴다(DBL_MAX 쌍·비정규 수 쌍이 넘치거나 0이 되지 않는다).
    const double largest = 1.7976931348623157e308;
    CHECK(Bits(Atan2(largest, largest)) == QuarterPiBits);
    const double tiny = BitCast<double>(uint64{1});
    CHECK(Bits(Atan2(tiny, tiny)) == QuarterPiBits &&
          Bits(Atan2(-tiny, -tiny)) == (ThreeQuarterPiBits | SignBit));
    // 2의 거듭제곱인 x > 0에서 비가 정확하면 Atan(y / x)와 비트가 같다(같은 핵, 같은 1/x 분기).
    // y의 부호는 결과 부호이고, x < 0은 π − 각이다(대칭은 반올림 한 번 안).
    for (int step = -64; step <= 64; ++step) {
        const double y = static_cast<double>(step) / 8.0;
        CHECK(Bits(Atan2(y, 4.0)) == Bits(Atan(y / 4.0)));
        CHECK(Bits(Atan2(y, 0.25)) == Bits(Atan(y * 4.0)));
        if (step != 0) {
            CHECK(Bits(Atan2(-y, 4.0)) == (Bits(Atan2(y, 4.0)) ^ SignBit));
            const double mirrored = Atan2(y, -4.0);
            const double reflected = (y > 0.0 ? 1.0 : -1.0) * 3.141592653589793 - Atan2(y, 4.0);
            CHECK(UlpDistance(mirrored, reflected) <= 1);
        }
    }

    // 한 바퀴의 편각은 −π에서 π로 단조 증가한다(x = cos, y = sin 근사 점 — 사분면·π/2 분기 경계를
    // 지난다).
    double previous = Atan2(-1e-12, -1.0);
    for (int step = 1; step < 4096; ++step) {
        const double turn = -1.0 + static_cast<double>(step) / 2048.0;
        const double value = Atan2(SinPi(turn), CosPi(turn));
        CHECK(value >= previous);
        previous = value;
    }

    uint64 hash = 0xCBF29CE484222325ull;
    uint32 state = 2029;
    for (int sample = 0; sample < 4096; ++sample) {
        state = state * 1664525u + 1013904223u;
        const double y = static_cast<double>(state) / 2147483648.0 - 1.0; // [−1, 1)
        state = state * 1664525u + 1013904223u;
        const double x = static_cast<double>(state) / 2147483648.0 - 1.0;
        hash = Fnv(hash, Bits(Atan2(y, x)));
        hash = Fnv(hash, Bits(Atan2(y * 1e3, x)));
        hash = Fnv(hash, Bits(Atan2(y, x * 1e-6)));
    }

    // 결과 비트가 바뀌면(Version을 올려야 하는 변경) 이 값과 Version을 함께 갱신한다.
    printf("DeterministicMath Atan2 digest (Version %u): 0x%016llX\n", Version,
           static_cast<unsigned long long>(hash));
    CHECK(Version == 1);
    CHECK(hash == Atan2DigestValue);
}

// 머티리얼 해석기 함수 아홉의 정확도(생성 기준값 표 — Docs/Design/CoreDataFoundations.ko.md 2.3절).
// 상한은 2.2절: Exp·Log 1, Log10·Asin·Tan·Sinh·Cosh·Tanh 2, Fmod 0(정확).
TEST(DeterministicMath_MaterialFunctionsAccuracy) {
    CheckReference("Exp", reference::ExpReference, 1, [](double x, double) { return Exp(x); });
    CheckReference("Log", reference::LogReference, 1, [](double x, double) { return Log(x); });
    CheckReference("Log10", reference::Log10Reference, 2,
                   [](double x, double) { return Log10(x); });
    CheckReference("Asin", reference::AsinReference, 2, [](double x, double) { return Asin(x); });
    CheckReference("Tan", reference::TanReference, 2, [](double x, double) { return Tan(x); });
    CheckReference("Sinh", reference::SinhReference, 2, [](double x, double) { return Sinh(x); });
    CheckReference("Cosh", reference::CoshReference, 2, [](double x, double) { return Cosh(x); });
    CheckReference("Tanh", reference::TanhReference, 2, [](double x, double) { return Tanh(x); });
    CheckReference("Fmod", reference::FmodReference, 0,
                   [](double x, double y) { return Fmod(x, y); });
}

// 머티리얼 해석기 함수 아홉의 특수값·대칭과 결과 비트 고정(Docs/Design/CoreDataFoundations.ko.md
// 2.2절 — Ignis 14.9.2절). 기존 digest와 따로 고정한다(Log2·Pow의 핵을 나눴지만 연산은 같다 —
// DeterministicMath_GoldenDigest가 확인한다).
TEST(DeterministicMath_MaterialFunctionsSpecialValuesAndDigest) {
    constexpr uint64 HalfPiBits = 0x3FF921FB54442D18ull;
    const double payload = BitCast<double>(uint64{0xFFF8000000000ABC});
    const double infinity = 1e300 * 1e300;
    const double tiny = BitCast<double>(uint64{1});

    // Exp: 0 → 1, ±Inf, 넘침·0 경계, NaN.
    CHECK(Exp(0.0) == 1.0 && Exp(-0.0) == 1.0 && Exp(infinity) == infinity);
    CHECK(Bits(Exp(-infinity)) == Bits(0.0) && Bits(Exp(payload)) == CanonicalNaN);
    CHECK(Exp(710.0) == infinity && Bits(Exp(-746.0)) == Bits(0.0) && Exp(1e-300) == 1.0);
    CHECK(Exp(-745.0) > 0.0 && Exp(709.78) < infinity);

    // Log·Log10: 특수값은 Log2와 같다. Log10(10^k)는 정확한 k다.
    CHECK(Bits(Log(1.0)) == Bits(0.0) && Bits(Log10(1.0)) == Bits(0.0));
    CHECK(Log(0.0) == -infinity && Log(-0.0) == -infinity && Log10(0.0) == -infinity);
    CHECK(Bits(Log(-1.0)) == CanonicalNaN && Bits(Log10(-tiny)) == CanonicalNaN);
    CHECK(Bits(Log(payload)) == CanonicalNaN && Log(infinity) == infinity &&
          Log10(infinity) == infinity);
    double power = 1.0;
    for (int k = 1; k <= 22; ++k) {
        power *= 10.0;
        if (Log10(power) != static_cast<double>(k)) {
            printf("Log10(1e%d) is not exact\n", k);
            CHECK(false);
        }
    }

    CHECK(Log10(0.001) == -3.0 && Log(tiny) < -744.0);

    // Asin: ±0·±1·정의역 밖·NaN·비정규 수, 홀함수, 단조 증가.
    CHECK(Bits(Asin(0.0)) == Bits(0.0) && Bits(Asin(-0.0)) == SignBit);
    CHECK(Bits(Asin(1.0)) == HalfPiBits && Bits(Asin(-1.0)) == (HalfPiBits | SignBit));
    CHECK(Bits(Asin(BitCast<double>(uint64{0x3FF0000000000001}))) == CanonicalNaN);
    CHECK(Bits(Asin(payload)) == CanonicalNaN && Bits(Asin(-infinity)) == CanonicalNaN);
    CHECK(Bits(Asin(tiny)) == 1 &&
          Asin(BitCast<double>(uint64{0x3FEFFFFFFFFFFFFF})) < 1.5707963267948966);
    double previous = Asin(-1.0);
    for (int step = 1; step <= 4096; ++step) {
        const double x = -1.0 + static_cast<double>(step) / 2048.0;
        const double value = Asin(x);
        CHECK(value >= previous);
        CHECK(Bits(Asin(-x)) == (Bits(value) ^ SignBit));
        previous = value;
    }

    // Tan: ±0·±Inf·NaN, 작은 |x|는 그대로, 홀함수, 큰 |x|는 SinPi/CosPi, tan(π/4) ≈ 1.
    CHECK(Bits(Tan(0.0)) == Bits(0.0) && Bits(Tan(-0.0)) == SignBit);
    CHECK(Bits(Tan(infinity)) == CanonicalNaN && Bits(Tan(payload)) == CanonicalNaN);
    CHECK(Bits(Tan(1e-300)) == Bits(1e-300) && Bits(Tan(tiny)) == 1);
    const double quarter = Tan(0.7853981633974483);
    CHECK(quarter > 1.0 - 3e-16 && quarter < 1.0 + 3e-16);
    const double bigs[] = {1647101.0, 1e7, 1e300};
    for (double big : bigs) {
        const double turns = big / 3.141592653589793;
        CHECK(Bits(Tan(big)) == Bits(SinPi(turns) / CosPi(turns)));
    }

    for (int step = 1; step <= 1024; ++step) {
        const double x = static_cast<double>(step) / 64.0;
        CHECK(Bits(Tan(-x)) == (Bits(Tan(x)) ^ SignBit));
    }

    // Sinh·Cosh·Tanh: ±0·±Inf·NaN, 작은 |x|, 넘침, tanh 포화, 홀·짝함수, cosh² − sinh² = 1.
    CHECK(Bits(Sinh(0.0)) == Bits(0.0) && Bits(Sinh(-0.0)) == SignBit && Cosh(-0.0) == 1.0);
    CHECK(Bits(Tanh(-0.0)) == SignBit && Sinh(infinity) == infinity &&
          Sinh(-infinity) == -infinity);
    CHECK(Cosh(-infinity) == infinity && Tanh(infinity) == 1.0 && Tanh(-infinity) == -1.0);
    CHECK(Bits(Sinh(payload)) == CanonicalNaN && Bits(Cosh(payload)) == CanonicalNaN &&
          Bits(Tanh(payload)) == CanonicalNaN);
    CHECK(Bits(Sinh(1e-300)) == Bits(1e-300) && Bits(Tanh(tiny)) == 1 && Cosh(1e-9) == 1.0);
    CHECK(Sinh(711.0) == infinity && Sinh(-711.0) == -infinity && Cosh(-711.0) == infinity);
    CHECK(Sinh(710.0) < infinity && Tanh(23.0) == 1.0 && Tanh(-23.0) == -1.0);
    for (int step = 1; step <= 1024; ++step) {
        const double x = static_cast<double>(step) / 128.0;
        CHECK(Bits(Sinh(-x)) == (Bits(Sinh(x)) ^ SignBit));
        CHECK(Bits(Cosh(-x)) == Bits(Cosh(x)));
        CHECK(Bits(Tanh(-x)) == (Bits(Tanh(x)) ^ SignBit));
        if (x <= 1.0) {
            const double unit = Cosh(x) * Cosh(x) - Sinh(x) * Sinh(x);
            CHECK(unit > 1.0 - 8e-15 && unit < 1.0 + 8e-15);
        }
    }

    // Fmod: 부호는 x, 나누어떨어지면 ±0, |x| < |y|면 x, 특수값, 비정규 수와 큰 지수 차.
    CHECK(Fmod(5.5, 2.0) == 1.5 && Fmod(-5.5, 2.0) == -1.5 && Fmod(5.5, -2.0) == 1.5);
    CHECK(Bits(Fmod(6.0, 3.0)) == Bits(0.0) && Bits(Fmod(-6.0, 3.0)) == SignBit);
    CHECK(Bits(Fmod(-0.0, 3.0)) == SignBit && Fmod(1.0, 3.0) == 1.0 && Fmod(-1.0, -3.0) == -1.0);
    CHECK(Fmod(2.5, infinity) == 2.5 && Bits(Fmod(infinity, 2.0)) == CanonicalNaN);
    CHECK(Bits(Fmod(1.0, 0.0)) == CanonicalNaN && Bits(Fmod(1.0, -0.0)) == CanonicalNaN);
    CHECK(Bits(Fmod(payload, 1.0)) == CanonicalNaN && Bits(Fmod(1.0, payload)) == CanonicalNaN);
    CHECK(Bits(Fmod(BitCast<double>(uint64{7}), BitCast<double>(uint64{3}))) == 1);
    CHECK(Bits(Fmod(1.7976931348623157e308, tiny)) == Bits(0.0));
    CHECK(Fmod(1e300, 3.0) >= 0.0 && Fmod(1e300, 3.0) < 3.0);

    uint64 hash = 0xCBF29CE484222325ull;
    uint32 state = 2030;
    for (int sample = 0; sample < 4096; ++sample) {
        state = state * 1664525u + 1013904223u;
        const double x = static_cast<double>(state) / 2147483648.0 - 1.0; // [−1, 1)
        state = state * 1664525u + 1013904223u;
        const double y = static_cast<double>(state) / 2147483648.0 - 1.0;
        hash = Fnv(hash, Bits(Exp(x * 700.0)));
        hash = Fnv(hash, Bits(Log((x + 1.0) * 1e3)));
        hash = Fnv(hash, Bits(Log10((y + 1.0) * 1e-3)));
        hash = Fnv(hash, Bits(Asin(x)));
        hash = Fnv(hash, Bits(Tan(x * 10.0)));
        hash = Fnv(hash, Bits(Sinh(x * 20.0)));
        hash = Fnv(hash, Bits(Cosh(y * 20.0)));
        hash = Fnv(hash, Bits(Tanh(x * 5.0)));
        hash = Fnv(hash, Bits(Fmod(x * 100.0, y * 7.0)));
    }

    // 결과 비트가 바뀌면(Version을 올려야 하는 변경) 이 값과 Version을 함께 갱신한다.
    printf("DeterministicMath material functions digest (Version %u): 0x%016llX\n", Version,
           static_cast<unsigned long long>(hash));
    CHECK(Version == 1);
    CHECK(hash == MaterialFunctionsDigestValue);
}

TEST(DeterministicMath_SrgbByteTablesAreExact) {
    // 256개 byte 모두 왕복하고 decode 표는 단조 증가한다.
    for (int value = 0; value < 256; ++value) {
        CHECK(LinearToSrgbByte(SrgbByteToLinear(static_cast<uint8>(value))) == value);
        if (value != 0) {
            CHECK(SrgbByteToLinear(static_cast<uint8>(value)) >
                  SrgbByteToLinear(static_cast<uint8>(value - 1)));
        }

        // 표 값은 double 구간 함수를 float로 반올림한 값과 같다(경계에서 충분히 떨어져 있다).
        CHECK(SrgbByteToLinear(static_cast<uint8>(value)) ==
              static_cast<float>(SrgbToLinear(static_cast<double>(value) / 255.0)));
    }

    // 경계 t_k와 그 바로 아래 float: 부호화 값이 k + 0.5 이상/미만이고 byte가 k + 1/k다. 정확한 값
    // 기준 최소 여유(약 2e-9)가 double 오차보다 훨씬 커서 double 구간 함수로 판정할 수 있다.
    for (int k = 0; k < 255; ++k) {
        const float threshold = BitCast<float>(deterministic::detail::SrgbEncodeThresholdBits[k]);
        const float below = BitCast<float>(deterministic::detail::SrgbEncodeThresholdBits[k] - 1u);
        CHECK(LinearToSrgb(threshold) * 255.0 >= k + 0.5);
        CHECK(LinearToSrgb(below) * 255.0 < k + 0.5);
        CHECK(LinearToSrgbByte(threshold) == k + 1 && LinearToSrgbByte(below) == k);
    }

    CHECK(LinearToSrgbByte(-1.0f) == 0 && LinearToSrgbByte(0.0f) == 0 &&
          LinearToSrgbByte(1.0f) == 255);
    CHECK(LinearToSrgbByte(BitCast<float>(0x7FC00000u)) == 0 && LinearToSrgbByte(2.0f) == 255);
    CHECK(LinearToSrgbByte(BitCast<float>(0x7F800000u)) == 255 &&
          LinearToSrgbByte(BitCast<float>(1u)) == 0);
}

TEST(DeterministicMath_GoldenDigest) {
    // 모든 함수와 분기(비정규 결과·입력, 큰 인자, 지지 경계, 여러 lobes, 범위 밖 sRGB, byte 표)를
    // 덮는 고정 시드 표본의 출력 비트 digest다.
    uint64 hash = 0xCBF29CE484222325ull;
    uint32 state = 2026;
    auto next = [&state]() noexcept {
        state = state * 1664525u + 1013904223u;
        return static_cast<double>(state) / 4294967296.0; // [0, 1)
    };
    for (int sample = 0; sample < 4096; ++sample) {
        const double x = next();
        const double y = next();
        hash = Fnv(hash, Bits(Exp2(x * 2110.0 - 1080.0)));
        hash = Fnv(hash, Bits(Exp2(x * 40.0 - 20.0)));
        hash = Fnv(hash, Bits(Log2(Exp2(y * 2090.0 - 1074.0) * (1.0 + x))));
        hash = Fnv(hash, Bits(Pow(x * 4.0, y * 20.0 - 10.0)));
        hash = Fnv(hash, Bits(Pow(Exp2(x * 600.0 - 300.0), y * 4.0 - 2.0)));
        hash = Fnv(hash, Bits(SinPi(x * 8.0 - 4.0)));
        hash = Fnv(hash, Bits(CosPi(x * 8.0 - 4.0)));
        hash = Fnv(hash, Bits(SinPi((y - 0.5) * 1e16)));
        hash = Fnv(hash, Bits(CosPi((y - 0.5) * 1e16)));
        hash = Fnv(hash, Bits(Sinc(x * 20.0 - 10.0)));
        hash = Fnv(hash, Bits(Lanczos(x * 6.0 - 3.0, 3)));
        hash = Fnv(hash, Bits(Lanczos(x * 8.0 - 4.0, 1 + static_cast<int>(y * 4.0))));
        hash = Fnv(hash, Bits(SrgbToLinear(x * 2.0 - 0.5)));
        hash = Fnv(hash, Bits(LinearToSrgb(x * 2.0 - 0.5)));
        hash = Fnv(hash, Bits(Gamma22ToLinear(x * 2.0 - 0.25)));
        hash = Fnv(hash, Bits(RoundHalfEven((x - 0.5) * 1e6)));
        hash = Fnv(hash, LinearToSrgbByte(static_cast<float>(x * 1.25 - 0.1)));
    }

    for (int value = 0; value < 256; ++value) {
        hash = Fnv(hash, BitCast<uint32>(SrgbByteToLinear(static_cast<uint8>(value))));
    }

    // 결과 비트가 바뀌면(Version을 올려야 하는 변경) 이 값과 Version을 함께 갱신한다.
    printf("DeterministicMath digest (Version %u): 0x%016llX\n", Version,
           static_cast<unsigned long long>(hash));
    CHECK(Version == 1);
    CHECK(hash == 0xD39825CFC3A07088ull);
}

TEST(DeterministicMath_EnvironmentRunRestoresResultsUnderFlushToZero) {
    const uint64 original = platform::detail::ReadFloatingPointControl();
    const uint64 expected = SubnormalDigest();
    printf("DeterministicMath subnormal digest: 0x%016llX\n",
           static_cast<unsigned long long>(expected));
    CHECK(expected == SubnormalDigestValue);

    // 다른 코드가 FTZ를 켜 놓은 상황: 기본 환경 밖에서 계산하면 비정규 결과가 0이 되어 digest가
    // 달라지고(이 시험의 민감도), RunWithDeterministicFloatingPoint 안에서 계산하면 기본 환경과
    // 같은 비트가 나온다.
    platform::detail::WriteFloatingPointControl(original | platform::detail::FlushToZeroBit());
    const uint64 flushed = SubnormalDigest();
    uint64 deterministic = 0;
    const bool changed = platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { *static_cast<uint64*>(context) = SubnormalDigest(); },
        &deterministic);
    const bool flushStillOn =
        (platform::detail::ReadFloatingPointControl() & platform::detail::FlushToZeroBit()) != 0;
    platform::detail::WriteFloatingPointControl(original);

    CHECK(flushed != expected);
    CHECK(changed && flushStillOn);
    CHECK(deterministic == expected);
    CHECK(platform::IsDeterministicFloatingPointEnvironment());
}
} // namespace deterministic_math_tests_file
