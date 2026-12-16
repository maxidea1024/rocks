#include <UiWorld/GameViewportDpiScale.h>

namespace rocks {

namespace {

// UE 기본 DPI 곡선 키다(BaseEngine.ini UIScaleCurve — 짧은 변 픽셀, 배율).
struct DpiCurveKey {
    float side;
    float scale;
};

constexpr DpiCurveKey GameViewportDpiCurve[] = {
    {480.0f, 0.444f}, {720.0f, 0.666f}, {1080.0f, 1.0f}, {8640.0f, 8.0f}};
constexpr usize GameViewportDpiCurveCount =
    sizeof(GameViewportDpiCurve) / sizeof(GameViewportDpiCurve[0]);

} // namespace

float GameViewportDpiScale(uint32 width, uint32 height) noexcept {
    const float side = static_cast<float>(width < height ? width : height);
    if (side <= GameViewportDpiCurve[0].side) {
        return GameViewportDpiCurve[0].scale;
    }

    for (usize index = 1; index < GameViewportDpiCurveCount; ++index) {
        const DpiCurveKey& upper = GameViewportDpiCurve[index];
        if (side <= upper.side) {
            const DpiCurveKey& lower = GameViewportDpiCurve[index - 1];
            const float t = (side - lower.side) / (upper.side - lower.side);
            return lower.scale + (upper.scale - lower.scale) * t;
        }
    }

    return GameViewportDpiCurve[GameViewportDpiCurveCount - 1].scale;
}

} // namespace rocks
