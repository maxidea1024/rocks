#include "DemoWindowIcons.h"
#include "DemoFiles.h"

#include <UiRender/VectorImageRaster.h>

namespace rocks::ui {

namespace {

// 엔진 폴더 기준 로고 경로다(창 제목 막대 앱 아이콘과 같은 그림 — WindowStyle::appIcon).
constexpr StringView LogoPath = "Content/Ui/Icons/Common/RocksLogo.svg";
constexpr usize IconBytesPerPixel = 4;

} // namespace

DemoWindowIcons::DemoWindowIcons(Allocator& allocator) noexcept
    : allocator_(allocator), pixels_(allocator) {
}

Result<void> DemoWindowIcons::Load() noexcept {
    count_ = 0;
    Array<uint8> svg(allocator_);
    auto read = ReadEngineFile(LogoPath, svg);
    if (!read) {
        return read;
    }

    // 먼저 전체 버퍼를 잡아 둔다(그림 span이 가리키는 동안 다시 할당하지 않는다).
    usize total = 0;
    for (uint32 size : Sizes) {
        total += static_cast<usize>(size) * size * IconBytesPerPixel;
    }

    if (!pixels_.TryResize(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> one(allocator_);
    usize offset = 0;
    for (usize i = 0; i < SizeCount; ++i) {
        auto drawn = RasterizeVectorImage(allocator_, svg.View(), Sizes[i], one);
        if (!drawn) {
            count_ = 0;
            return drawn;
        }

        for (usize b = 0; b < one.Size(); ++b) {
            pixels_[offset + b] = one[b];
        }

        images_[i] = {Sizes[i], Sizes[i], Span<const uint8>(pixels_.Data() + offset, one.Size())};
        offset += one.Size();
    }

    count_ = SizeCount;
    return Result<void>::Success();
}

Span<const platform::WindowIconImage> DemoWindowIcons::Images() const noexcept {
    return Span<const platform::WindowIconImage>(images_, count_);
}

} // namespace rocks::ui
