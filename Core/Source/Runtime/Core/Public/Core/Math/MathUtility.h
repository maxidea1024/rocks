#pragma once

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Traits.h>
#include <Platform/PlatformMath.h>
#include <Platform/Memory.h>

namespace rocks::math {

// Core 수학의 scalar 진입점이다. 계산은 CPU별로 선택된 platform::PlatformMath에 위임한다.
// 좌표·단위 규약은 UE 5.8과 같다: 왼손 좌표계, +X 전방, +Y 오른쪽, +Z 위(UE Vector.h:84-100),
// 길이는 cm(UE WorldSettings.h:593-595 WorldToMeters — "1uu = 1cm would be 100.0", 기본값 100은
// WorldSettings.cpp:127), 시간은 초. 각도 단위는 API마다 다르며 UE와 같게 둔다:
// Rotator는 도(degree, UE Rotator.h:24), 삼각함수·축-각 quaternion·두 벡터 사이 각은 라디안(UE
// GenericPlatformMath.h:521-522, Quat.h:912-921). 함수 이름이나 주석에 단위를 적는다.
// 허용 오차가 필요한 함수는 오차를 호출자가 명시한다. 모든 검사에 쓰는 전역 epsilon은 없다.
// 부동소수 함수는 float/double만 받는다. Min·Max·Clamp·Square는 정수(bool 제외)도, Abs·Sign은
// 부호 있는 정수도 받는다(UE TGenericPlatformMath·FMath 템플릿과 같다 —
// Docs/Design/CoreDetailedSpec G01). 인자 타입이 섞이면 추론되지 않으므로 Max<uint32>(a, 1)처럼
// 타입을 정한다.
template <typename T>
inline constexpr bool IsFloatingPointV = IsSameV<T, float> || IsSameV<T, double>;

// 비교·선택 함수가 받는 정수다(bool은 값 비교 의미가 없어 뺀다).
template <typename T>
inline constexpr bool IsScalarIntegerV = IsIntegralV<T> && !IsSameV<T, bool>;

template <typename T>
inline constexpr bool IsScalarV = IsFloatingPointV<T> || IsScalarIntegerV<T>;

// 부호가 있는 scalar다(Abs·Sign).
template <typename T>
inline constexpr bool IsSignedScalarV =
    IsFloatingPointV<T> || (IsScalarIntegerV<T> && IsSignedV<T>);

template <typename T>
    requires IsFloatingPointV<T>
inline constexpr T Pi = static_cast<T>(3.141592653589793238462643383279502884L);

template <typename T>
    requires IsFloatingPointV<T>
inline constexpr T TwoPi = static_cast<T>(6.283185307179586476925286766559005768L);

template <typename T>
    requires IsFloatingPointV<T>
inline constexpr T HalfPi = static_cast<T>(1.570796326794896619231321691639751442L);

template <typename T>
    requires IsFloatingPointV<T>
constexpr T DegreesToRadians(T degrees) noexcept {
    return degrees * (Pi<T> / static_cast<T>(180));
}

template <typename T>
    requires IsFloatingPointV<T>
constexpr T RadiansToDegrees(T radians) noexcept {
    return radians * (static_cast<T>(180) / Pi<T>);
}

// ---- 분류·부호 ----
template <typename T>
    requires IsFloatingPointV<T>
constexpr bool IsNaN(T value) noexcept {
    return platform::PlatformMath::IsNaN(value);
}

template <typename T>
    requires IsFloatingPointV<T>
constexpr bool IsFinite(T value) noexcept {
    return platform::PlatformMath::IsFinite(value);
}

// 정수의 최솟값(NumericLimits<T>::Min())은 양수로 나타낼 수 없어 계약 위반(Fatal)이다.
template <typename T>
    requires IsSignedScalarV<T>
constexpr T Abs(T value) noexcept {
    if constexpr (IsFloatingPointV<T>) {
        return platform::PlatformMath::Abs(value);
    } else {
        ROCKS_ASSERT(value != NumericLimits<T>::Min());
        return value < static_cast<T>(0) ? static_cast<T>(-value) : value;
    }
}

template <typename T>
    requires IsFloatingPointV<T>
constexpr T CopySign(T magnitude, T sign) noexcept {
    return platform::PlatformMath::CopySign(magnitude, sign);
}

// (a < b) ? a : b. NaN이 섞이면 b를 반환하므로 NaN 검사를 대신하지 않는다.
template <typename T>
    requires IsScalarV<T>
constexpr T Min(T a, T b) noexcept {
    if constexpr (IsFloatingPointV<T>) {
        return platform::PlatformMath::Min(a, b);
    } else {
        return a < b ? a : b;
    }
}

// (a > b) ? a : b. NaN이 섞이면 b를 반환한다.
template <typename T>
    requires IsScalarV<T>
constexpr T Max(T a, T b) noexcept {
    if constexpr (IsFloatingPointV<T>) {
        return platform::PlatformMath::Max(a, b);
    } else {
        return b < a ? a : b;
    }
}

// minimum <= maximum이 전제다(위반은 Fatal). value가 NaN이면 NaN을 그대로 반환한다.
template <typename T>
    requires IsScalarV<T>
constexpr T Clamp(T value, T minimum, T maximum) noexcept {
    ROCKS_ASSERT(minimum <= maximum);
    if (value < minimum) {
        return minimum;
    }
    if (maximum < value) {
        return maximum;
    }
    return value;
}

// 정수 오버플로는 호출자 몫이다(UE와 같다).
template <typename T>
    requires IsScalarV<T>
constexpr T Square(T value) noexcept {
    return value * value;
}

// -1, 0, +1을 반환한다. ±0은 +0, NaN은 NaN이다.
template <typename T>
    requires IsSignedScalarV<T>
constexpr T Sign(T value) noexcept {
    if (value > static_cast<T>(0)) {
        return static_cast<T>(1);
    }
    if (value < static_cast<T>(0)) {
        return static_cast<T>(-1);
    }
    if constexpr (IsFloatingPointV<T>) {
        return IsNaN(value) ? value : static_cast<T>(0);
    } else {
        return static_cast<T>(0);
    }
}

// t=0이면 정확히 a, t=1이면 정확히 b를 반환한다. 그 밖에는 a + (b - a) * t이며 [0,1] 밖은
// 외삽한다. 유한한 a, b의 차이가 overflow하면(예: -FLT_MAX와 FLT_MAX) a(1 - t) + bt로 계산해
// [0,1] 구간에서 유한한 결과를 유지한다. t가 0 또는 1이면 해당 끝점만 반환하므로 반대쪽 끝점의
// NaN은 결과에 나타나지 않는다. 그 밖의 NaN 입력은 NaN이다.
template <typename T>
    requires IsFloatingPointV<T>
constexpr T Lerp(T a, T b, T t) noexcept {
    if (t == static_cast<T>(0)) {
        return a;
    }
    if (t == static_cast<T>(1)) {
        return b;
    }
    const T difference = b - a;
    if (!IsFinite(difference) && IsFinite(a) && IsFinite(b)) {
        const T fromA = a * (static_cast<T>(1) - t);
        const T fromB = b * t;
        return fromA + fromB;
    }
    const T scaled = difference * t;
    return a + scaled;
}

// NaN을 전파하는 최소·최대다. 어느 쪽이든 NaN이면 NaN을 반환한다. 경계 누적처럼 NaN 입력이
// 이후 단계에서 사라지면 안 되는 곳에 쓴다(Min/Max는 NaN이면 두 번째 인자를 반환한다).
template <typename T>
    requires IsFloatingPointV<T>
constexpr T MinPropagateNaN(T a, T b) noexcept {
    if (IsNaN(a)) {
        return a;
    }
    if (IsNaN(b)) {
        return b;
    }
    return a < b ? a : b;
}

template <typename T>
    requires IsFloatingPointV<T>
constexpr T MaxPropagateNaN(T a, T b) noexcept {
    if (IsNaN(a)) {
        return a;
    }
    if (IsNaN(b)) {
        return b;
    }
    return a > b ? a : b;
}

// |a - b| <= tolerance. tolerance는 0 이상의 절대 오차다. NaN이 섞이면 false다.
template <typename T>
    requires IsFloatingPointV<T>
constexpr bool IsNearlyEqual(T a, T b, T tolerance) noexcept {
    return Abs(a - b) <= tolerance;
}

template <typename T>
    requires IsFloatingPointV<T>
constexpr bool IsNearlyZero(T value, T tolerance) noexcept {
    return Abs(value) <= tolerance;
}

// ---- 이름 있는 허용 오차 상수(UE UE_SMALL_NUMBER·UE_KINDA_SMALL_NUMBER 대응, 값도 같다) ----
// 어떤 함수에도 묵시적으로 적용되지 않는다. 비교 함수에 명시적으로 넘겨 의도를 드러낸다:
//   math::IsNearlyEqual(a, b, math::KindaSmallNumber<float>)
// 절대 오차이므로 값의 크기에 맞는지 호출자가 판단한다. 예: float 월드 좌표 1e6 cm(10 km) 근처의
// 간격은 0.0625 cm라 1e-4는 사실상 정확 비교가 되고, 정규화된 값이나 작은 각도에는 너무 클 수 있다.
// 크기에 비례하는 비교가 필요하면 IsNearlyEqualRelative 또는 IsNearlyEqualByUlps를 쓴다.
template <typename T>
    requires IsFloatingPointV<T>
inline constexpr T SmallNumber = static_cast<T>(1.0e-8);

template <typename T>
    requires IsFloatingPointV<T>
inline constexpr T KindaSmallNumber = static_cast<T>(1.0e-4);

// 1과 그다음 표현 가능한 값의 차이(FLT_EPSILON·DBL_EPSILON)다.
template <typename T>
    requires IsFloatingPointV<T>
inline constexpr T MachineEpsilon = IsSameV<T, float> ? static_cast<T>(1.1920928955078125e-7)
                                                      : static_cast<T>(2.220446049250313080847e-16);

// |a - b| <= max(absoluteTolerance, relativeTolerance * max(|a|, |b|)).
// 0 근처에서는 절대 오차, 큰 값에서는 상대 오차가 지배한다. NaN이 섞이면 false다.
template <typename T>
    requires IsFloatingPointV<T>
constexpr bool IsNearlyEqualRelative(T a, T b, T relativeTolerance, T absoluteTolerance) noexcept {
    const T difference = Abs(a - b);
    if (difference <= absoluteTolerance) {
        return true;
    }
    return difference <= relativeTolerance * Max(Abs(a), Abs(b));
}

// 표현 가능한 값의 간격(ULP) 단위 비교다(UE IsNearlyEqualByULP와 같은 규칙). NaN은 false, 무한대는
// 같은 부호의 무한대와만 같고, +0과 -0은 0 ULP 차이다. maxUlps는 0 이상이어야 한다.
template <typename T>
    requires IsFloatingPointV<T>
constexpr bool IsNearlyEqualByUlps(T a, T b, uint64 maxUlps) noexcept {
    if (IsNaN(a) || IsNaN(b)) {
        return false;
    }
    if (!IsFinite(a) || !IsFinite(b)) {
        return a == b;
    }
    if constexpr (IsSameV<T, float>) {
        // 부호-크기 표현을 0이 중앙인 단조 정수로 바꿔 0을 넘는 차이도 연속으로 센다.
        auto ordered = [](float value) constexpr {
            const uint32 raw = platform::BitCast<uint32>(value);
            return (raw & 0x80000000u) != 0
                       ? static_cast<int64>(0x80000000u) - static_cast<int64>(raw & 0x7fffffffu)
                       : static_cast<int64>(0x80000000u) + raw;
        };
        const int64 distance = ordered(a) - ordered(b);
        return static_cast<uint64>(distance < 0 ? -distance : distance) <= maxUlps;
    } else {
        auto ordered = [](double value) constexpr {
            const uint64 raw = platform::BitCast<uint64>(value);
            return (raw & 0x8000000000000000ull) != 0
                       ? 0x8000000000000000ull - (raw & 0x7fffffffffffffffull)
                       : 0x8000000000000000ull + raw;
        };
        const uint64 left = ordered(a);
        const uint64 right = ordered(b);
        return (left > right ? left - right : right - left) <= maxUlps;
    }
}

namespace detail {

// 부호 비트를 뒤집는다. 부동소수 연산(fneg·0 − x)을 거치지 않아 비정규 값도 그대로 남는다.
template <typename T>
constexpr T FlipSign(T value) noexcept {
    if constexpr (IsSameV<T, float>) {
        return platform::BitCast<float>(platform::BitCast<uint32>(value) ^ 0x80000000u);
    } else {
        return platform::BitCast<double>(platform::BitCast<uint64>(value) ^ 0x8000000000000000ull);
    }
}

// double 크기(부호 비트를 뺀 비트, NaN 아님)를 0 쪽으로 자른 float 크기 비트와 그 변환이
// 정확했는지다.
struct FloatMagnitude {
    uint32 bits = 0;
    bool exact = true;
};

constexpr FloatMagnitude TruncateToFloatMagnitude(uint64 magnitude) noexcept {
    // float의 가장 큰 유한값과 +Inf의 비트다.
    constexpr uint32 LargestFiniteBits = 0x7f7fffffu;
    constexpr uint32 InfinityBits = 0x7f800000u;
    const uint64 exponent = magnitude >> 52;
    const uint64 fraction = magnitude & 0xfffffffffffffull;
    if (exponent == 0x7ffu) {
        return FloatMagnitude{InfinityBits, true};
    }
    if (magnitude == 0) {
        return FloatMagnitude{0, true};
    }
    if (exponent == 0) {
        // double 비정규 값(2^-1022 미만)은 float의 가장 작은 비정규 값(2^-149)보다 작다.
        return FloatMagnitude{0, false};
    }
    const int64 unbiased = static_cast<int64>(exponent) - 1023;
    if (unbiased > 127) {
        return FloatMagnitude{LargestFiniteBits, false};
    }
    if (unbiased >= -126) {
        // float 정규 값: 지수를 다시 치우치고 가수 위 23비트를 남긴다.
        const uint32 bits =
            (static_cast<uint32>(unbiased + 127) << 23) | static_cast<uint32>(fraction >> 29);
        return FloatMagnitude{bits, (fraction & ((uint64{1} << 29) - 1)) == 0};
    }
    // float 비정규 값: 크기 = significand · 2^(unbiased − 52) = m · 2^-149이므로
    // m = significand · 2^(unbiased + 97)이다(unbiased ≤ −127이라 오른쪽 이동이 30비트 이상).
    const uint64 significand = fraction | (uint64{1} << 52);
    const int64 shift = -97 - unbiased;
    if (shift >= 64) {
        return FloatMagnitude{0, false};
    }
    const uint64 kept = significand >> shift;
    const bool exact = (significand & ((uint64{1} << shift) - 1)) == 0;
    return FloatMagnitude{static_cast<uint32>(kept), exact};
}

// double을 float로 방향 반올림한다. upward이면 value 이상인 가장 작은 float, 아니면 value 이하인
// 가장 큰 float다. 정수 비트 연산만 쓴다.
constexpr float ToFloatDirected(double value, bool upward) noexcept {
    const uint64 raw = platform::BitCast<uint64>(value);
    const uint64 magnitude = raw & 0x7fffffffffffffffull;
    const bool negative = (raw >> 63) != 0;
    const uint32 sign = negative ? 0x80000000u : 0u;
    if (magnitude > 0x7ff0000000000000ull) {
        // NaN은 부호를 지킨 조용한 NaN이다.
        return platform::BitCast<float>(sign | 0x7fc00000u);
    }
    const FloatMagnitude truncated = TruncateToFloatMagnitude(magnitude);
    // 0 쪽으로 자른 값은 양수에서는 아래쪽, 음수에서는 위쪽이다. 반대 방향이 필요하고 정확하지
    // 않으면 크기를 한 ULP 키운다(가장 큰 유한값 다음은 무한대, 비정규 끝 다음은 가장 작은 정규
    // 값이다).
    const bool awayFromZero = upward != negative;
    const uint32 bits = awayFromZero && !truncated.exact ? truncated.bits + 1 : truncated.bits;
    return platform::BitCast<float>(sign | bits);
}

} // namespace detail

// value보다 큰 표현 가능한 값 중 가장 작은 값이다(IEEE 754 nextUp, 양의 방향 한 ULP). NaN은 그대로,
// +Inf는 +Inf, -Inf는 Lowest(), ±0은 가장 작은 양의 비정규 값이다. 반올림 오차를 바깥쪽으로 덮는
// 보수적 경계(예: 공간 인덱스의 float 상대 경계)를 만들 때 쓴다. 정수 비트 연산만 쓰므로 부동소수
// 환경(반올림 방식·FTZ·DAZ)의 영향을 받지 않는다.
//
// 사용 예:
//   const float lower = math::NextDown(math::ToFloatRoundedDown(minimum - center));
template <typename T>
    requires IsFloatingPointV<T>
constexpr T NextUp(T value) noexcept {
    if constexpr (IsSameV<T, float>) {
        const uint32 raw = platform::BitCast<uint32>(value);
        const uint32 magnitude = raw & 0x7fffffffu;
        if (magnitude > 0x7f800000u || raw == 0x7f800000u) {
            return value;
        }
        if (magnitude == 0) {
            return platform::BitCast<float>(uint32{1});
        }
        return platform::BitCast<float>((raw & 0x80000000u) != 0 ? raw - 1 : raw + 1);
    } else {
        const uint64 raw = platform::BitCast<uint64>(value);
        const uint64 magnitude = raw & 0x7fffffffffffffffull;
        if (magnitude > 0x7ff0000000000000ull || raw == 0x7ff0000000000000ull) {
            return value;
        }
        if (magnitude == 0) {
            return platform::BitCast<double>(uint64{1});
        }
        return platform::BitCast<double>((raw & 0x8000000000000000ull) != 0 ? raw - 1 : raw + 1);
    }
}

// value보다 작은 표현 가능한 값 중 가장 큰 값이다(IEEE 754 nextDown, 음의 방향 한 ULP). NextUp의
// 대칭이며 -Inf는 -Inf, +Inf는 Max(), ±0은 가장 작은 음의 비정규 값이다. 정수 비트 연산만 쓴다.
template <typename T>
    requires IsFloatingPointV<T>
constexpr T NextDown(T value) noexcept {
    return detail::FlipSign(NextUp(detail::FlipSign(value)));
}

// value 이하인 float 중 가장 큰 값이다(방향 반올림, 아래쪽). 결과는 항상 value 이하이므로 하한을
// float로 좁혀도 원래 구간을 잃지 않는다. 비정규 값을 포함해 정확하며, 정수 비트 연산만 쓰므로
// 부동소수 환경(반올림 방식·FTZ·DAZ)과 무관하게 같은 비트를 낸다. float 범위를 넘는 큰 유한 양수는
// NumericLimits<float>::Max(), 그보다 작은 유한 음수는 -Inf, ±Inf는 그대로, NaN은 NaN이다.
//
// 사용 예(double 구간 [minimum, maximum]을 덮는 float 구간):
//   const float lower = math::ToFloatRoundedDown(minimum);
//   const float upper = math::ToFloatRoundedUp(maximum);
constexpr float ToFloatRoundedDown(double value) noexcept {
    return detail::ToFloatDirected(value, false);
}

// value 이상인 float 중 가장 작은 값이다(방향 반올림, 위쪽). ToFloatRoundedDown의 대칭이며 float
// 범위를 넘는 큰 유한 양수는 +Inf, 그보다 작은 유한 음수는 NumericLimits<float>::Lowest(), ±Inf는
// 그대로, NaN은 NaN이다.
constexpr float ToFloatRoundedUp(double value) noexcept {
    return detail::ToFloatDirected(value, true);
}

// ---- CPU별 구현으로 위임하는 함수. 특수값 규약은 GenericPlatformMath.h를 따른다. ----
template <typename T>
    requires IsFloatingPointV<T>
T Sqrt(T value) noexcept {
    return platform::PlatformMath::Sqrt(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T InvSqrt(T value) noexcept {
    return platform::PlatformMath::InvSqrt(value);
}

// 빠른 근사다. 정밀도 요구가 있는 계산과 결정성이 필요한 계산에는 InvSqrt를 쓴다.
template <typename T>
    requires IsFloatingPointV<T>
T InvSqrtEstimate(T value) noexcept {
    return platform::PlatformMath::InvSqrtEstimate(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Sin(T radians) noexcept {
    return platform::PlatformMath::Sin(radians);
}

template <typename T>
    requires IsFloatingPointV<T>
T Cos(T radians) noexcept {
    return platform::PlatformMath::Cos(radians);
}

template <typename T>
    requires IsFloatingPointV<T>
T Tan(T radians) noexcept {
    return platform::PlatformMath::Tan(radians);
}

template <typename T>
    requires IsFloatingPointV<T>
T Asin(T value) noexcept {
    return platform::PlatformMath::Asin(value);
}

// UE FMath::FastAsin과 같은 계산의 빠른 asin(라디안)이다(UnrealMathUtility.h:819-854).
// - float: |value|에 대한 UE의 7차 minimax 다항식 × sqrt(1 - |value|)로 acos(|value|)를 근사한 뒤
//   asin으로 바꾼다. 계수·상수(π/2 대신 1.5707963050f — FastAsin(0) = 0이 되게 고른 값)와 연산
//   순서가 UE와 같아 같은 입력에 같은 bit를 낸다. |value| > 1은 1로 자른 것과 같다(±1.5707963050f).
//   [-1, 1] 절대 오차는 약 2.3e-7 rad(1e-6 간격 전수 측정 최대 2.22e-7)이다. NaN은 NaN이다.
// - double: UE와 같이 근사 없이 Asin이다.
// Rotator::TryFromQuaternion의 float 경로가 UE FQuat4f::Rotator와 같은 pitch를 내도록 쓴다. 정확한
// 값이 필요하면 Asin을 쓴다.
//   const float radians = math::FastAsin(0.5f); // 0x3f060a92 ≈ 0.523598790
inline float FastAsin(float value) noexcept {
    constexpr float FastAsinHalfPi = 1.5707963050f;
    const bool nonnegative = value >= 0.0f;
    const float magnitude = Abs(value);
    float oneMinus = 1.0f - magnitude;
    if (oneMinus < 0.0f) {
        oneMinus = 0.0f;
    }

    const float root = Sqrt(oneMinus);
    float result = -0.0012624911f * magnitude + 0.0066700901f;
    result = result * magnitude - 0.0170881256f;
    result = result * magnitude + 0.0308918810f;
    result = result * magnitude - 0.0501743046f;
    result = result * magnitude + 0.0889789874f;
    result = result * magnitude - 0.2145988016f;
    result = result * magnitude + FastAsinHalfPi;
    result *= root; // acos(|value|)
    return nonnegative ? FastAsinHalfPi - result : result - FastAsinHalfPi;
}

inline double FastAsin(double value) noexcept {
    return Asin(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Acos(T value) noexcept {
    return platform::PlatformMath::Acos(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Atan(T value) noexcept {
    return platform::PlatformMath::Atan(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Atan2(T y, T x) noexcept {
    return platform::PlatformMath::Atan2(y, x);
}

template <typename T>
    requires IsFloatingPointV<T>
T Floor(T value) noexcept {
    return platform::PlatformMath::Floor(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Ceil(T value) noexcept {
    return platform::PlatformMath::Ceil(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Trunc(T value) noexcept {
    return platform::PlatformMath::Trunc(value);
}

// 0.5 경계는 0에서 멀어지는 방향이다.
template <typename T>
    requires IsFloatingPointV<T>
T Round(T value) noexcept {
    return platform::PlatformMath::Round(value);
}

template <typename T>
    requires IsFloatingPointV<T>
T Fmod(T dividend, T divisor) noexcept {
    return platform::PlatformMath::Fmod(dividend, divisor);
}

// 각도를 (-pi, pi] 구간으로 감는다. 유한하지 않은 입력은 NaN이다.
// 큰 각도는 float의 2pi 표현 오차만큼 결과가 달라질 수 있으므로 누적 각도는 double로 유지한다.
template <typename T>
    requires IsFloatingPointV<T>
T UnwindRadians(T radians) noexcept {
    T wrapped = Fmod(radians, TwoPi<T>);
    if (wrapped > Pi<T>) {
        wrapped -= TwoPi<T>;
    } else if (wrapped <= -Pi<T>) {
        wrapped += TwoPi<T>;
    }
    return wrapped;
}

// sin과 cos을 함께 계산한다. 결과는 Sin/Cos를 각각 호출한 것과 같다.
template <typename T>
    requires IsFloatingPointV<T>
void SinCos(T radians, T& sine, T& cosine) noexcept {
    sine = Sin(radians);
    cosine = Cos(radians);
}

// a에서 b로 가는 최소 각 차이(라디안, (-pi, pi])다. UE FindDeltaAngleRadians 대응.
template <typename T>
    requires IsFloatingPointV<T>
T FindDeltaAngleRadians(T fromRadians, T toRadians) noexcept {
    return UnwindRadians(toRadians - fromRadians);
}

// 도(degree) 각도를 [-180, 180] 구간으로 감는다(UE FMath::UnwindDegrees와 같은 결과,
// UnrealMathUtility.h:949-964). UE처럼 [-180, 180] 안의 값은 그대로 두고(-180도 그대로), 180보다
// 크면 (-180, 180]로, -180보다 작으면 [-180, 180)으로 감는다(UE의 ±360 반복 루프와 같은 경계).
// Rotator::NormalizeAxis((-180, 180])와는 -180을 남기는 점만 다르다. UE와 다른 점: UE 루프는
// Inf에서 끝나지 않고 큰 값에서 뺄셈 반올림이 쌓인다. Rocks는 Fmod(정확)로 한 번에 감고, 유한하지
// 않은 입력은 NaN이다.
//   math::UnwindDegrees(190.0);  // -170
//   math::UnwindDegrees(-180.0); // -180
//   math::UnwindDegrees(-540.0); // -180
//   math::UnwindDegrees(540.0);  // 180
template <typename T>
    requires IsFloatingPointV<T>
T UnwindDegrees(T degrees) noexcept {
    constexpr T FullTurn = static_cast<T>(360);
    constexpr T HalfTurn = static_cast<T>(180);
    T wrapped = Fmod(degrees, FullTurn);
    if (wrapped > HalfTurn) {
        wrapped -= FullTurn;
    } else if (wrapped < -HalfTurn) {
        wrapped += FullTurn;
    }

    return wrapped;
}

// fromDegrees에서 toDegrees로 가는 최소 각 차이(도, [-180, 180])다. UE FindDeltaAngleDegrees
// (UnrealMathUtility.h:898-913, Wrap(Delta, -180, 180) — :610-634)와 경계 값이 같다: 차이가
// -180이나 -540처럼 -180 쪽에서 감기면 -180, 540처럼 180 쪽에서 감기면 180이다(UnwindDegrees와
// 같다).
template <typename T>
    requires IsFloatingPointV<T>
T FindDeltaAngleDegrees(T fromDegrees, T toDegrees) noexcept {
    return UnwindDegrees(toDegrees - fromDegrees);
}

// ---- 보간 ----

// x가 [edge0, edge1]에서 0→1로 매끄럽게 변하는 3차 Hermite 값 t²(3 - 2t)다.
// x <= edge0이면 0, x >= edge1이면 1이다. edge0 < edge1이 전제다(위반은 Fatal). NaN은 NaN이다.
// UE SmoothStep과 같은 결과이며 UE와 달리 edge 순서를 검사한다.
template <typename T>
    requires IsFloatingPointV<T>
constexpr T SmoothStep(T edge0, T edge1, T x) noexcept {
    ROCKS_ASSERT(edge0 < edge1);
    if (x <= edge0) {
        return static_cast<T>(0);
    }
    if (x >= edge1) {
        return static_cast<T>(1);
    }
    if (IsNaN(x)) {
        return x;
    }
    const T t = (x - edge0) / (edge1 - edge0);
    return t * t * (static_cast<T>(3) - static_cast<T>(2) * t);
}

// 3차 Hermite 보간이다. p0·p1은 끝점, t0·t1은 접선, alpha ∈ [0,1]. UE CubicInterp 대응.
template <typename T>
    requires IsFloatingPointV<T>
constexpr T CubicInterp(T p0, T t0, T p1, T t1, T alpha) noexcept {
    const T a2 = alpha * alpha;
    const T a3 = a2 * alpha;
    const T h00 = static_cast<T>(2) * a3 - static_cast<T>(3) * a2 + static_cast<T>(1);
    const T h10 = a3 - static_cast<T>(2) * a2 + alpha;
    const T h01 = static_cast<T>(-2) * a3 + static_cast<T>(3) * a2;
    const T h11 = a3 - a2;
    return h00 * p0 + h10 * t0 + h01 * p1 + h11 * t1;
}

// 매 프레임 호출하는 거리 비례 접근이다: current + (target - current) * clamp(dt * speed, 0, 1).
// speed <= 0이거나 dt * speed >= 1이면 target을 정확히 반환한다(UE FInterpTo와 같은 의미).
// UE와 달리 "충분히 가까우면 target"으로 바꾸는 숨은 거리 기준이 없으므로 점근적으로 접근한다.
// 도달 판정 거리가 필요하면 호출자가 IsNearlyEqual로 명시한다. dt는 초 단위이며 음수·NaN이면
// Fatal이다. current·target·speed 중 NaN이 있으면 NaN을 반환한다(유효해 보이는 값으로 바꾸지 않음).
template <typename T>
    requires IsFloatingPointV<T>
T InterpTo(T current, T target, T deltaSeconds, T speed) noexcept {
    ROCKS_ASSERT(deltaSeconds >= static_cast<T>(0));
    if (IsNaN(current) || IsNaN(target) || IsNaN(speed)) {
        return current + target + speed;
    }
    if (!(speed > static_cast<T>(0))) {
        return target;
    }
    const T alpha = deltaSeconds * speed;
    if (alpha >= static_cast<T>(1)) {
        return target;
    }
    return current + (target - current) * alpha;
}

// 매 프레임 최대 speed * dt만큼 일정 속도로 접근한다. 남은 거리가 그 이하이면 target을 정확히
// 반환한다(UE FInterpConstantTo 대응, 숨은 거리 기준 없음). dt·speed가 음수·NaN이면 Fatal이다.
// current나 target이 NaN이면(남은 거리가 NaN) NaN을 반환한다.
template <typename T>
    requires IsFloatingPointV<T>
T InterpConstantTo(T current, T target, T deltaSeconds, T speed) noexcept {
    ROCKS_ASSERT(deltaSeconds >= static_cast<T>(0) && speed >= static_cast<T>(0));
    if (current == target) {
        return target; // 같은 무한대끼리는 차가 NaN이므로 먼저 처리한다.
    }
    const T step = deltaSeconds * speed;
    const T distance = target - current;
    if (IsNaN(distance)) {
        return distance;
    }
    if (Abs(distance) <= step) {
        return target;
    }
    return current + CopySign(step, distance);
}

// 가장 가까운 grid 배수로 맞춘다. 0.5 경계는 grid 부호와 무관하게 +무한대 방향이다(|grid|를
// 쓴다). UE GridSnap은 음수 grid에서 경계 방향이 -무한대로 바뀐다. grid가 0이면 location을 그대로
// 반환한다.
template <typename T>
    requires IsFloatingPointV<T>
T GridSnap(T location, T grid) noexcept {
    if (grid == static_cast<T>(0)) {
        return location;
    }
    const T size = Abs(grid);
    return Floor((location + size / static_cast<T>(2)) / size) * size;
}

// value를 반열린 구간 [minimum, maximum)으로 주기적으로 감는다. minimum < maximum이 전제다
// (위반은 Fatal). 비유한 입력은 NaN이다. UE Wrap은 닫힌 구간에서 경계 선택 규칙이 달라 결과가
// max와 min 중 다른 쪽이 될 수 있다.
template <typename T>
    requires IsFloatingPointV<T>
T Wrap(T value, T minimum, T maximum) noexcept {
    ROCKS_ASSERT(minimum < maximum);
    const T size = maximum - minimum;
    T offset = Fmod(value - minimum, size);
    if (offset < static_cast<T>(0)) {
        offset += size;
    }
    const T wrapped = minimum + offset;
    // 음수 offset 보정의 반올림으로 maximum이 나오면 구간 시작으로 돌린다.
    return wrapped >= maximum ? minimum : wrapped;
}

// ---- 정수 변환: 결과가 범위 밖이거나 NaN이면 Fatal이다. 실패를 값으로 받으려면 Try*를 쓴다. ----
inline int32 FloorToInt32(float value) noexcept {
    return platform::PlatformMath::FloorToInt32(value);
}

inline int32 FloorToInt32(double value) noexcept {
    return platform::PlatformMath::FloorToInt32(value);
}

inline int32 CeilToInt32(float value) noexcept {
    return platform::PlatformMath::CeilToInt32(value);
}

inline int32 CeilToInt32(double value) noexcept {
    return platform::PlatformMath::CeilToInt32(value);
}

inline int32 RoundToInt32(float value) noexcept {
    return platform::PlatformMath::RoundToInt32(value);
}

inline int32 RoundToInt32(double value) noexcept {
    return platform::PlatformMath::RoundToInt32(value);
}

inline int32 TruncToInt32(float value) noexcept {
    return platform::PlatformMath::TruncToInt32(value);
}

inline int32 TruncToInt32(double value) noexcept {
    return platform::PlatformMath::TruncToInt32(value);
}

inline int64 FloorToInt64(double value) noexcept {
    return platform::PlatformMath::FloorToInt64(value);
}

inline int64 RoundToInt64(double value) noexcept {
    return platform::PlatformMath::RoundToInt64(value);
}

// 실패하면 false를 반환하고 output을 바꾸지 않는다.
inline bool TryFloorToInt32(double value, int32& output) noexcept {
    return platform::PlatformMath::TryFloorToInt32(value, output);
}

inline bool TryRoundToInt32(double value, int32& output) noexcept {
    return platform::PlatformMath::TryRoundToInt32(value, output);
}

inline bool TryTruncToInt32(double value, int32& output) noexcept {
    return platform::PlatformMath::TryTruncToInt32(value, output);
}

inline bool TryCeilToInt32(double value, int32& output) noexcept {
    return platform::PlatformMath::TryCeilToInt32(value, output);
}

} // namespace rocks::math
