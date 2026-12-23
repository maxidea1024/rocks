#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Atlas/LightmapAtlasPlacement.h>
#include <IgnisCore/Atlas/LightmapAtlasSize.h>

namespace rocks::ignis {

// 할당들을 나눠 담은 atlas들이다.
struct LightmapAtlasLayout {
    explicit LightmapAtlasLayout(Allocator& allocator) noexcept
        : atlases(allocator), placements(allocator) {
    }

    Array<LightmapAtlasSize> atlases;
    // 할당마다의 자리다. 순서는 넣은 순서와 같다.
    Array<LightmapAtlasPlacement> placements;
};

} // namespace rocks::ignis
