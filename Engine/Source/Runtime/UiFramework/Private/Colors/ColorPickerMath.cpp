#include <Core/Math/MathUtility.h>
#include <UiFramework/Colors/ColorPickerMath.h>

namespace rocks::ui {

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

} // namespace rocks::ui
