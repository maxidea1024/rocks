#include <UiWindowHost/Services/DesktopScreenColor.h>

#include <PlatformWindow/ScreenPixel.h>

namespace rocks::ui {

Result<ScreenColorSample> DesktopScreenColor::ReadUnderCursor() noexcept {
    auto pixel = platform::ReadScreenPixelUnderCursor();
    if (!pixel) {
        return Result<ScreenColorSample>::Failure(pixel.Error());
    }

    ScreenColorSample sample;
    sample.position = pixel.Value().position;
    sample.color = LinearColor::FromSRGB(pixel.Value().color);
    return Result<ScreenColorSample>::Success(sample);
}

} // namespace rocks::ui
