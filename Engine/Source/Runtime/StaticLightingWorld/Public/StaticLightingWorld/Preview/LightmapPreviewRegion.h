#pragma once

#include <Base/Types.h>

namespace rocks {

// 미리보기 atlas 안의 texel 사각형이다(LightmapPreview).
struct LightmapPreviewRegion {
    // LightmapPreviewDesc::atlases 번호다.
    uint32 atlas = 0;
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;

    usize TexelCount() const noexcept {
        return static_cast<usize>(width) * height;
    }

    bool operator==(const LightmapPreviewRegion&) const noexcept = default;
};

} // namespace rocks
