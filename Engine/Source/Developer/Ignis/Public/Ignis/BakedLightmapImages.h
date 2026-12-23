#pragma once

#include <Base/Types.h>
#include <IgnisCore/Atlas/LightmapAtlasImages.h>

namespace rocks {

// 다 만든 atlas 하나의 텍스처 원본이다.
struct BakedLightmapImages {
    // BakedLightmapBuilder::Atlases의 번호다.
    uint32 atlas = 0;
    ignis::LightmapAtlasImages images;
};

} // namespace rocks
