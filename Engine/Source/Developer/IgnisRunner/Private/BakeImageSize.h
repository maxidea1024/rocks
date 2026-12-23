#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 그림의 크기(texel)다.
struct BakeImageSize {
    uint32 width = 0;
    uint32 height = 0;

    uint64 TexelCount() const noexcept {
        return static_cast<uint64>(width) * height;
    }
};

} // namespace rocks::ignis
