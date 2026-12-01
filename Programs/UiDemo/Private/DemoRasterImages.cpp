#include "DemoRasterImages.h"
#include "DemoFiles.h"
#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>

#include <UiRender/VectorImageRaster.h>

namespace rocks::ui {

namespace {

constexpr usize RasterBytesPerPixel = 4;

} // namespace

DemoRasterImages::DemoRasterImages(Allocator& allocator, StringView enginePath,
                                   Span<const uint32> sizes) noexcept
    : allocator_(allocator), path_(enginePath), sizes_(sizes), pixels_(allocator) {
}

Result<void> DemoRasterImages::Load() noexcept {
    count_ = 0;
    if (sizes_.Size() > MaxImages) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> svg(allocator_);
    auto read = ReadEngineFile(path_, svg);
    if (!read) {
        return read;
    }

    // 먼저 전체 버퍼를 잡아 둔다(그림 span이 가리키는 동안 다시 할당하지 않는다).
    usize total = 0;
    for (uint32 size : sizes_) {
        total += static_cast<usize>(size) * size * RasterBytesPerPixel;
    }

    if (!pixels_.TryResize(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> one(allocator_);
    usize offset = 0;
    for (usize i = 0; i < sizes_.Size(); ++i) {
        auto drawn = RasterizeVectorImage(allocator_, svg.View(), sizes_[i], one);
        if (!drawn) {
            return drawn;
        }

        for (usize b = 0; b < one.Size(); ++b) {
            pixels_[offset + b] = one[b];
        }

        images_[i] = {sizes_[i], sizes_[i], Span<const uint8>(pixels_.Data() + offset, one.Size())};
        offset += one.Size();
    }

    count_ = sizes_.Size();
    return Result<void>::Success();
}

Span<const platform::WindowIconImage> DemoRasterImages::Images() const noexcept {
    return Span<const platform::WindowIconImage>(images_, count_);
}

void ApplyEyeDropperCursor(platform::Window& window,
                           Span<const platform::WindowIconImage> images) noexcept {
    if (images.IsEmpty()) {
        return;
    }

    auto set =
        window.SetCursorImages(input::MouseCursor::EyeDropper, images, EyeDropperCursorHotspot);
    if (!set) {
        Log::Info(LogUiDemo, "EyeDropper cursor image is not set ({Error})", set.Error());
    }
}

} // namespace rocks::ui
