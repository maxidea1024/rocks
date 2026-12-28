#pragma once

#include <Base/Guid.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkAtlas.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkObject.h>

namespace rocks::ignis {

// 게시한 자료 하나(LevelLightingData)의 texel 상태 전부다(Docs/Design/Ignis 14.19.6절).
struct LightmapTexelMarkSet {
    explicit LightmapTexelMarkSet(Allocator& allocator) noexcept
        : atlases(allocator), objects(allocator) {
    }

    // LevelLightingData::publishId다. 다르면 다른 게시의 상태다.
    Guid publishId;
    // LevelLightingData::atlases와 같은 순서다.
    Array<LightmapTexelMarkAtlas> atlases;
    // (key, lod) 오름차순이다.
    Array<LightmapTexelMarkObject> objects;
};

} // namespace rocks::ignis
