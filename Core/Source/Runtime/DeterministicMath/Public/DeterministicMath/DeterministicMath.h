#pragma once

#include <Base/Types.h>

// 결정적 수학: 같은 입력에 대해 Windows x64·macOS arm64·Android arm64에서 같은 결과 비트를 내는
// 함수다 (UE에는 대응 기능이 없다 — UE 텍스처 빌드는 CRT 수학을 쓴다).
//
// 언제 쓰나: 결과가 너겟 키·쿠킹 패키지 바이트에 들어가는 계산(텍스처 색 변환·크기 조정 필터
// 등). 런타임 게임 코드는 빠른 PlatformMath를 쓴다. 예외: 조명 굽기가 값을 그대로 쓰는 런타임 함수
// (MaterialRuntime EvaluateMaterialConstants — Docs/Design/Ignis 결정 IGD56)는 이 모듈을 쓴다.
//
// 보장과 전제:
// - IEEE 754 기본 연산(+ − × ÷)과 정수·비트 연산만 쓰고 CRT 수학 함수(pow·exp·log·sin·floor 등)를
//   부르지 않는다. 빌드 전체가 -ffp-contract=off이고 fast-math를 쓰지 않는다. 정밀도가 필요한 곳은
//   오차 없는 변환(Dekker·Knuth)으로 두 double의 합을 쓴다.
// - 부동소수점 환경이 기본(nearest, 비정규 수 보존)이어야 한다. 결정성이 필요한 작업은
//   platform::RunWithDeterministicFloatingPoint 안에서
//   계산한다(Platform/FloatingPointEnvironment.h).
// - 결과가 NaN이면 항상 고정 quiet NaN(double 0x7FF8000000000000)이다(CPU마다 다른 기본 NaN 비트를
//   쓰지 않는다).
// - 정확도는 결정성과 별개다. 상한(가장 가까운 double까지의 비트 거리)은 생성한 고정밀 기준값 표로
//   시험한다: Exp2·Log2·Acos 1, Pow·sRGB·Gamma22 2, SinPi·CosPi 2(비정규 결과는 1 더), Cos·Atan·
//   Atan2 2.
//   결과 비트를 바꾸는 변경은 Version을 올린다(너겟 키·cookKey에 들어간다).
//
// 사용 예:
//   double linear = deterministic::SrgbToLinear(0.5);          // sRGB 부호화 값 → 선형
//   uint8 byte = deterministic::LinearToSrgbByte(0.21404114f); // 선형 → 8비트 sRGB(정확한 반올림)
//   double weight = deterministic::Lanczos(0.75, 3);            // Lanczos3 필터 가중치
namespace rocks::deterministic {

// 결과 비트가 바뀌는 변경마다 올린다.
inline constexpr uint32 Version = 1;

// 정수 부분·내림·짝수 반올림이다(±0·±Inf는 그대로, NaN은 고정 NaN).
ROCKS_DETERMINISTICMATH_API double Trunc(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Floor(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double RoundHalfEven(double x) noexcept;

// 2^x·log2(x)·x^y다.
// - Exp2: x ≥ 1024이면 +Inf, 결과가 비정규 수 범위면 비정규 수, 너무 작으면 +0.
// - Log2: x < 0·NaN은 고정 NaN, 0은 −Inf, +Inf는 +Inf.
// - Pow: Pow(x, ±0) = 1과 Pow(1, y) = 1은 다른 입력이 NaN이어도 성립한다(C pow와 같다). 그 밖의 NaN
//   입력과 base < 0(−Inf 포함, 이 모듈은 음수 밑을 다루지 않는다)은 고정 NaN. ±0 밑은 부호를 보지
//   않는다: Pow(±0, y > 0) = +0, Pow(±0, y < 0) = +Inf. Pow(+Inf, y > 0) = +Inf, Pow(+Inf, y < 0) =
//   +0. y = ±Inf면 base > 1과 y > 0이 같을 때 +Inf, 다를 때 +0.
ROCKS_DETERMINISTICMATH_API double Exp2(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Log2(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Pow(double base, double exponent) noexcept;

// sin(πx)·cos(πx)다. 정수·반정수에서 정확히 0·±1이며 0의 부호는 IEEE 754-2019 권고를 따른다
// (SinPi(±n) = ±0, CosPi(n + ½) = +0). ±Inf·NaN은 고정 NaN.
ROCKS_DETERMINISTICMATH_API double SinPi(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double CosPi(double x) noexcept;

// SinPi(x)와 CosPi(x)를 한 번에 구한다. 결과는 둘을 따로 부른 것과 bit까지 같다. 각도가 흩어져 있을
// 때(고른 방향을 많이 뽑을 때) 훨씬 빠르다.
struct SinCos {
    double sine = 0.0;
    double cosine = 0.0;
};

ROCKS_DETERMINISTICMATH_API SinCos SinCosPi(double x) noexcept;

// cos(x)(라디안)다. 3단 Cody-Waite π/2 축소(4분면 번호 n ≤ 2^20 — |x| ≲ 2^20·π/2 — 에서 정확 —
// 정확도 상한 2 ulp)로 sin·cos 핵을 고른다. 그보다 큰 |x|는 CosPi(|x|/π)로 결정적인 [−1, 1] 값을
// 내지만 정확도는 보장하지 않는다. ±Inf·NaN은 고정 NaN. 커브 쿠킹 평가의 Cardano 세
// 실근(Docs/Design/CurveData 5.9절 D22)이 쓴다.
ROCKS_DETERMINISTICMATH_API double Cos(double x) noexcept;

// sin(x)(라디안)다. Cos와 같은 축소·핵(정확도 상한 2 ulp, 큰 |x|는 SinPi(|x|/π)로 결정적인 값),
// 홀함수(Sin(−0) = −0), ±Inf·NaN은 고정 NaN. 텍스처 Angular 필터의 원뿔 각 sinf(AssetSystem 12.18
// TP6)가 쓴다.
ROCKS_DETERMINISTICMATH_API double Sin(double x) noexcept;

// arctan(x)(라디안, [−π/2, π/2])다. 정확도 상한 2 ulp, ±Inf → ±π/2(가장 가까운 double), ±0 → ±0,
// NaN → 고정 NaN. 커브 쿠킹 평가의 가중 접선 각도(UE atanf 자리 — CurveData 5.9절)가 쓴다.
ROCKS_DETERMINISTICMATH_API double Atan(double x) noexcept;

// atan2(y, x)(라디안, [−π, π] — 점 (x, y)의 편각)다. 정확도 상한 2 ulp(결과가 비정규 수가 아닐 때).
// 특수값은 C99 부록 F와 같다: y = ±0이면 x > 0·+0에서 ±0, x < 0·−0에서 ±π. x = ±0(y ≠ 0)이면 ±π/2.
// y = ±Inf이면 x가 +Inf ±π/4, −Inf ±3π/4, 유한 ±π/2. x = +Inf(y 유한)이면 ±0, x = −Inf면 ±π.
// 결과의 부호는 y의 부호다. NaN 입력은 고정 NaN. 텍스처 빌드의 위도·경도 Cube 변환(UE atan2 —
// Docs/Design/Renderer 28.10절)이 쓴다.
//
// 사용 예:
//   const double angle = deterministic::Atan2(1.0, -1.0); // 3π/4
ROCKS_DETERMINISTICMATH_API double Atan2(double y, double x) noexcept;

// arccos(x)(라디안, [0, π])다. Acos(1) = +0, Acos(−1) = π(가장 가까운 double), |x| > 1·NaN은
// 고정 NaN. MikkTSpace 패치·가중 법선의 코너 각(Docs/Design/MeshAnimationAssets 결정 MA-D5)이 쓴다.
ROCKS_DETERMINISTICMATH_API double Acos(double x) noexcept;

// 아래 아홉은 Ignis 머티리얼 해석기(Docs/Design/Ignis 14.9.2절 — HLSL exp·log·log10·asin·tan·
// sinh·cosh·tanh와 float %)가 float 피연산자를 double로 넓혀 부르고 float로 한 번 반올림한다.
// 정확도 상한은 Exp·Log 1 ulp, 나머지 2 ulp(비정규 결과는 1 더), Fmod는 정확하다.
//
// 사용 예:
//   const float value = static_cast<float>(deterministic::Exp(static_cast<double>(x)));

// e^x다. x > 709.78…은 +Inf, 결과가 비정규 수 범위면 비정규 수, 너무 작으면 +0. −Inf → +0, +Inf →
// +Inf, NaN → 고정 NaN.
ROCKS_DETERMINISTICMATH_API double Exp(double x) noexcept;

// ln x·log10 x다. 특수값은 Log2와 같다(x < 0·NaN → 고정 NaN, ±0 → −Inf, +Inf → +Inf).
// Log10(10^k)는 정확한 k다.
ROCKS_DETERMINISTICMATH_API double Log(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Log10(double x) noexcept;

// arcsin(x)(라디안, [−π/2, π/2])다. ±1 → ±π/2(가장 가까운 double), ±0 → ±0, |x| > 1·NaN → 고정 NaN.
ROCKS_DETERMINISTICMATH_API double Asin(double x) noexcept;

// tan(x)(라디안)다. Cos와 같은 축소(|x| ≲ 2^20·π/2에서 정확도 상한 2 ulp, 그보다 크면 결정적인
// 값이지만 정확도는 보장하지 않는다). 홀함수(Tan(−0) = −0), ±Inf·NaN → 고정 NaN.
ROCKS_DETERMINISTICMATH_API double Tan(double x) noexcept;

// 쌍곡 함수다. Sinh·Tanh는 홀함수(−0 → −0), Sinh(±Inf) = ±Inf, Cosh(±Inf) = +Inf, Tanh(±Inf) = ±1.
// |x| > 710.47…의 Sinh·Cosh는 넘쳐 ±Inf·+Inf다. NaN → 고정 NaN.
ROCKS_DETERMINISTICMATH_API double Sinh(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Cosh(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Tanh(double x) noexcept;

// x를 y로 나눈 정확한 나머지 x − n·y(n = trunc(x/y)를 정확히 — C fmod 뜻)다. 결과는 늘 double로
// 표현되므로 반올림이 없다. 부호는 x(±0 보존), |x| < |y|면 x, y = ±0·x = ±Inf·NaN 입력 → 고정 NaN,
// x 유한이고 y = ±Inf면 x.
ROCKS_DETERMINISTICMATH_API double Fmod(double x, double y) noexcept;

// sinc(x) = sin(πx)/(πx), sinc(0) = 1. Lanczos(x, lobes) = sinc(x)·sinc(x/lobes)(|x| < lobes), 그
// 밖 0.
ROCKS_DETERMINISTICMATH_API double Sinc(double x) noexcept;
ROCKS_DETERMINISTICMATH_API double Lanczos(double x, int lobes) noexcept;

// IEC 61966-2-1 sRGB 구간 함수다. 범위 밖 값은 같은 식을 이어서 쓴다(음수는 선형 구간).
ROCKS_DETERMINISTICMATH_API double SrgbToLinear(double encoded) noexcept;
ROCKS_DETERMINISTICMATH_API double LinearToSrgb(double linear) noexcept;
// x^(11/5)(옛 감마 2.2 해석, UE bUseLegacyGamma — 지수는 정확한 2.2다). 0 이하는 0.
ROCKS_DETERMINISTICMATH_API double Gamma22ToLinear(double encoded) noexcept;

// 8비트 sRGB → 선형: decode(value/255)를 가장 가까운 float로 반올림한 값(생성 표, 정확).
ROCKS_DETERMINISTICMATH_API float SrgbByteToLinear(uint8 value) noexcept;
// 선형 → 8비트 sRGB: round-half-up(encode(linear)·255)를 정확히 계산한다(경계 표 이분 탐색).
// NaN·0 이하는 0, 1 이상은 255.
ROCKS_DETERMINISTICMATH_API uint8 LinearToSrgbByte(float linear) noexcept;

} // namespace rocks::deterministic
