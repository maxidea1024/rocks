#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <IgnisCore/Atlas/LightmapAtlasImages.h>

namespace rocks {

// 다 만든 atlas 하나의 텍스처 원본이다.
struct BakedLightmapImages {
    // BakedLightmapBuilder::Atlases의 번호다.
    uint32 atlas = 0;
    ignis::LightmapAtlasImages images;
    // atlas의 texel마다 ignis::LightmapTexelMark다. 행 우선이고 빈틈이 없다. 게시가 보기 모드의
    // 파일로 쓴다(Docs/Design/Ignis 14.19.6절).
    Array<uint8> texelMarks;
};

} // namespace rocks
