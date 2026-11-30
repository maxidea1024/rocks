#include <UiCore/ColorWheelImage.h>
#include <UiRender/GeneratedUiImages.h>

namespace rocks::ui {

Result<usize> RegisterGeneratedUiImages(VectorImageAtlas& atlas) noexcept {
    auto wheel =
        atlas.RegisterGenerated(ColorWheelImagePath, ColorWheelImageSize,
                                VectorImageGenerator::CreateLambda(
                                    [](uint32 width, uint32 height, Span<uint8> rgba) noexcept {
                                        GenerateColorWheelPixels(width, height, rgba);
                                    }));
    if (!wheel) {
        return Result<usize>::Failure(wheel.Error());
    }

    return Result<usize>::Success(1);
}

} // namespace rocks::ui
