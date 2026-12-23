#pragma once

#include <Base/Types.h>
#include <IgnisCore/Atlas/LightmapAtlasSize.h>

namespace rocks {

// 게시할 라이트맵 atlas 하나다(Docs/Design/Ignis 14.15.9절).
struct BakedLightmapAtlas {
    // 결과를 넣을 Level이다(BakeExtractResult::publishLevels의 번호).
    uint32 level = 0;
    // 그 Level의 자료 안에서 센 번호다(LevelLightingData::atlases의 번호).
    uint32 indexInLevel = 0;
    ignis::LightmapAtlasSize size;
};

} // namespace rocks
