#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/ColorWheelImage.h>

namespace rocks::ui {

namespace {

constexpr usize WheelBytesPerPixel = 4;
constexpr float DegreesPerTurn = 360.0f;

} // namespace

void GenerateColorWheelPixels(uint32 width, uint32 height, Span<uint8> rgba) noexcept {
    if (rgba.Size() != static_cast<usize>(width) * height * WheelBytesPerPixel || width == 0 ||
        height == 0) {
        return;
    }

    const float centerX = static_cast<float>(width) * 0.5f;
    const float centerY = static_cast<float>(height) * 0.5f;
    const float radius = math::Min(centerX, centerY);
    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - centerX;
            const float dy = static_cast<float>(y) + 0.5f - centerY;
            const float distance = math::Sqrt(dx * dx + dy * dy);
            float hue = math::RadiansToDegrees(math::Atan2(dy, dx));
            if (hue < 0) {
                hue += DegreesPerTurn;
            }

            const float saturation = math::Min(distance / radius, 1.0f);
            const Color encoded =
                LinearColor(hue, saturation, 1.0f, 1.0f).HSVToLinearRGB().ToSRGB();
            const float coverage = math::Clamp(radius - distance + 0.5f, 0.0f, 1.0f);
            uint8* pixel = rgba.Data() + (static_cast<usize>(y) * width + x) * WheelBytesPerPixel;
            pixel[0] = encoded.r;
            pixel[1] = encoded.g;
            pixel[2] = encoded.b;
            pixel[3] = static_cast<uint8>(coverage * 255.0f + 0.5f);
        }
    }
}

} // namespace rocks::ui
