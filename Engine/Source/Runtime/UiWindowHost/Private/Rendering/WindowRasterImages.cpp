#include <UiWindowHost/Rendering/WindowRasterImages.h>

#include <HostConfig/EngineFiles.h>
#include <UiRender/VectorImageRaster.h>

namespace rocks::ui {

namespace {

constexpr usize RasterBytesPerPixel = 4;

} // namespace

WindowRasterImages::WindowRasterImages(Allocator& allocator, StringView enginePath,
                                       Span<const uint32> sizes) noexcept
    : allocator_(allocator), path_(enginePath), sizes_(sizes), pixels_(allocator) {
}

Result<void> WindowRasterImages::Load() noexcept {
    count_ = 0;
    if (sizes_.Size() > MaxImages) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> svg(allocator_);
    if (auto read = ReadEngineFile(path_, DefaultMaxEngineFileBytes, svg); !read) {
        return read;
    }

    // 먼저 전체 버퍼를 잡아 둔다(그림 span이 가리키는 동안 다시 할당하지 않는다).
    usize total = 0;
    for (uint32 size : sizes_) {
        total += static_cast<usize>(size) * size * RasterBytesPerPixel;
    }

    if (auto sized = pixels_.TryResize(total); !sized) {
        return sized;
    }

    Array<uint8> one(allocator_);
    usize offset = 0;
    for (usize i = 0; i < sizes_.Size(); ++i) {
        if (auto drawn = RasterizeVectorImage(allocator_, svg.View(), sizes_[i], one); !drawn) {
            return drawn;
        }

        // 래스터 결과는 정사각형 RGBA여야 한다(미리 잡은 버퍼를 넘지 않게).
        if (one.Size() != static_cast<usize>(sizes_[i]) * sizes_[i] * RasterBytesPerPixel) {
            return Result<void>::Failure(ErrorCode::CorruptData);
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

Span<const platform::WindowIconImage> WindowRasterImages::Images() const noexcept {
    return Span<const platform::WindowIconImage>(images_, count_);
}

} // namespace rocks::ui
