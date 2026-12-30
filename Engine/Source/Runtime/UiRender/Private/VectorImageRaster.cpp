#include "RocksNanoSvg.h"
#include <Core/Math/MathUtility.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiRender/VectorImageRaster.h>

namespace rocks::ui {

namespace {

constexpr usize RasterBytesPerPixel = 4;

} // namespace

Result<void> RasterizeVectorImage(Allocator& allocator, Span<const uint8> svg, uint32 size,
                                  Array<uint8>& rgba) noexcept {
    if (svg.IsEmpty() || size == 0 || size > MaxVectorImagePixels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (svg.Size() > MaxVectorImageFileBytes) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    // nanosvg는 파싱하며 글자를 바꾸므로 끝이 0인 사본을 넘긴다.
    Array<char> text(allocator);
    if (!text.TryResize(svg.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < svg.Size(); ++i) {
        text[i] = static_cast<char>(svg[i]);
    }

    text[svg.Size()] = '\0';
    RocksNanoSvgImage* image = RocksNanoSvgParse(text.Data());
    if (image == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    float width = 0;
    float height = 0;
    RocksNanoSvgSize(image, &width, &height);
    if (!(width > 0) || !(height > 0)) {
        RocksNanoSvgDelete(image);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RocksNanoSvgRasterizer* rasterizer = RocksNanoSvgCreateRasterizer();
    if (rasterizer == nullptr ||
        !rgba.TryResize(static_cast<usize>(size) * size * RasterBytesPerPixel)) {
        if (rasterizer != nullptr) {
            RocksNanoSvgDeleteRasterizer(rasterizer);
        }

        RocksNanoSvgDelete(image);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& byte : rgba) {
        byte = 0;
    }

    const float side = static_cast<float>(size);
    const float scale = math::Min(side / width, side / height);
    const float tx = (side - width * scale) * 0.5f;
    const float ty = (side - height * scale) * 0.5f;
    RocksNanoSvgRasterize(rasterizer, image, tx, ty, scale, rgba.Data(), static_cast<int>(size),
                          static_cast<int>(size), static_cast<int>(size * RasterBytesPerPixel));
    RocksNanoSvgDeleteRasterizer(rasterizer);
    RocksNanoSvgDelete(image);
    return Result<void>::Success();
}

} // namespace rocks::ui
