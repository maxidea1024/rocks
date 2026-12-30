#include <Core/Math/MathUtility.h>
#include <UiFramework/Colors/ColorPickerMath.h>

namespace rocks::ui {

namespace {

// 툴팁 숫자 규칙(25.7절): 소수 최대 자릿수와 그 배율, PreRadix 0·1의 경계.
constexpr int32 ToolTipMaxFractionDigits = 3;
constexpr double ToolTipFractionScale = 1000.0;
constexpr double ToolTipOneDigitLimit = 10.0;
constexpr double ToolTipTwoDigitLimit = 100.0;
constexpr int32 ToolTipPrecisionBase = 2;
// 이 값 이상은 정수부만 쓴다(double의 정수 정밀도 2^53를 소수 3자리 배율로 나눈 값보다 작게).
constexpr double ToolTipFractionLimit = 1.0e12;
constexpr double DecimalRadix = 10.0;

// 반올림(짝수 쪽 — UE ERoundingMode::HalfToEven)이다.
double RoundHalfToEven(double value) noexcept {
    const double floor = math::Floor(value);
    const double rest = value - floor;
    if (rest > 0.5) {
        return floor + 1.0;
    }

    if (rest < 0.5) {
        return floor;
    }

    return math::Fmod(floor, 2.0) == 0.0 ? floor : floor + 1.0;
}

} // namespace

float WrapHue(float hue) noexcept {
    if (!math::IsFinite(hue)) {
        return 0.0f;
    }

    float wrapped = math::Fmod(hue, HueDegreesPerTurn);
    if (wrapped < 0) {
        wrapped += HueDegreesPerTurn;
    }

    // 음수 0에 가까운 값을 더하면 정확히 360이 될 수 있다.
    return wrapped >= HueDegreesPerTurn ? 0.0f : wrapped;
}

LinearColor HsvToLinearColor(LinearColor hsv) noexcept {
    return LinearColor(WrapHue(hsv.r), math::Clamp(hsv.g, 0.0f, 1.0f), hsv.b, hsv.a)
        .HSVToLinearRGB();
}

LinearColor ColorForDisplay(LinearColor value, bool useSrgb) noexcept {
    if (useSrgb) {
        return value;
    }

    LinearColor decoded = LinearColor::FromSRGB(value.QuantizeRound());
    decoded.a = value.a;
    return decoded;
}

bool AreColorsNearlyEqual(LinearColor a, LinearColor b) noexcept {
    return math::Abs(a.r - b.r) <= ColorEqualTolerance &&
           math::Abs(a.g - b.g) <= ColorEqualTolerance &&
           math::Abs(a.b - b.b) <= ColorEqualTolerance &&
           math::Abs(a.a - b.a) <= ColorEqualTolerance;
}

StringView WriteColorToolTipNumber(float value,
                                   char (&output)[ColorToolTipNumberCapacity]) noexcept {
    output[0] = '\0';
    if (!math::IsFinite(value) || value < 0.0f) {
        return {};
    }

    const double number = value;
    // PreRadix = max(0, trunc(log10(v + 1e-4))) — 정수부 자릿수 − 1이다.
    const double probe = number + static_cast<double>(ColorEqualTolerance);
    const int32 preRadix = probe >= ToolTipTwoDigitLimit   ? 2
                           : probe >= ToolTipOneDigitLimit ? 1
                                                           : 0;
    const int32 minimumDigits =
        preRadix < ToolTipPrecisionBase ? ToolTipPrecisionBase - preRadix : 0;
    // 정수부와 소수 3자리를 한 번에 반올림한다(0.9996 → 1.000).
    double whole = 0.0;
    int32 fraction = 0;
    int32 fractionDigits = 0;
    if (number < ToolTipFractionLimit) {
        const double scaled = RoundHalfToEven(number * ToolTipFractionScale);
        whole = math::Floor(scaled / ToolTipFractionScale);
        fraction = static_cast<int32>(scaled - whole * ToolTipFractionScale);
        fractionDigits = ToolTipMaxFractionDigits;
        // 끝 0은 최소 자릿수까지만 지운다.
        while (fractionDigits > minimumDigits && fraction % 10 == 0) {
            fraction /= 10;
            --fractionDigits;
        }
    } else {
        whole = RoundHalfToEven(number);
    }

    // 정수부(거꾸로 모은 뒤 뒤집는다).
    char digits[ColorToolTipNumberCapacity] = {};
    usize count = 0;
    do {
        const double digit = math::Fmod(whole, DecimalRadix);
        digits[count++] = static_cast<char>('0' + static_cast<int32>(digit));
        whole = math::Floor(whole / DecimalRadix);
    } while (whole >= 1.0 && count + ToolTipMaxFractionDigits + 2 < ColorToolTipNumberCapacity);
    usize length = 0;
    while (count > 0) {
        output[length++] = digits[--count];
    }

    if (fractionDigits > 0) {
        output[length++] = '.';
        char fractionText[ToolTipMaxFractionDigits] = {};
        for (int32 i = fractionDigits - 1; i >= 0; --i) {
            fractionText[i] = static_cast<char>('0' + fraction % 10);
            fraction /= 10;
        }

        for (int32 i = 0; i < fractionDigits; ++i) {
            output[length++] = fractionText[i];
        }
    }

    output[length] = '\0';
    return StringView(output, length);
}

} // namespace rocks::ui
