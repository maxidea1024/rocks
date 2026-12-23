#pragma once

#include <GraphicsTypes/PixelFormat.h>

namespace rocks::ui {

// 대상이 부호화한 값을 그대로 담는지다: sRGB 짝이 있는데 sRGB가 아닌 형식(RGBA8Unorm 등)이다.
inline bool StoresEncodedColor(graphics::PixelFormat format) noexcept {
    const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(format);
    return !info.srgb && info.srgbPair != graphics::PixelFormat::Unknown;
}

} // namespace rocks::ui
