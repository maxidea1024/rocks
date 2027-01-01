#pragma once

#include "ScreenRenderer.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace sandbox {

// 소스 쇼케이스·레벨 검사가 남긴 화면 하나다(두 호스트가 함께 쓴다). 픽셀은 행 우선 RGBA8이고
// 빌림이다. 다시 찍지 못했으면 픽셀이 비어 있거나 크기와 맞지 않는다(IsComplete로 본다).
struct ShowcasePicture {
    static constexpr rocks::usize PixelBytes = 4;
    static constexpr rocks::usize ColorChannels = 3;

    rocks::Span<const rocks::uint8> pixels;
    rocks::int32 width = 0;
    rocks::int32 height = 0;

    // slot에 남은 화면이다. renderer보다 오래 쓰지 않는다.
    static ShowcasePicture Of(const screen::ScreenRenderer& renderer, rocks::uint32 slot) noexcept {
        ShowcasePicture picture;
        picture.pixels = renderer.CapturedPixels(slot).View();
        picture.width = static_cast<rocks::int32>(renderer.CaptureWidth());
        picture.height = static_cast<rocks::int32>(renderer.CaptureHeight());
        return picture;
    }

    bool IsComplete() const noexcept {
        return width > 0 && height > 0 &&
               pixels.Size() == static_cast<rocks::usize>(width) *
                                    static_cast<rocks::usize>(height) * PixelBytes;
    }

    // 픽셀 하나의 첫 byte다. 화면 안이어야 한다.
    const rocks::uint8* At(rocks::int32 x, rocks::int32 y) const noexcept {
        return pixels.Data() + (static_cast<rocks::usize>(y) * static_cast<rocks::usize>(width) +
                                static_cast<rocks::usize>(x)) *
                                   PixelBytes;
    }
};

} // namespace sandbox
