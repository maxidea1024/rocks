#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

// 게시할 볼륨 라이트맵의 한 몫이다(Docs/Design/Ignis 14.18.8절). LevelLightingData::volumes의 항목
// 하나가 된다. 층 byte의 형식은 VolumeLightmapLayer의 설명과 같다(색은 RGBA8).
struct ROCKS_IGNIS_API BakedVolumePart {
    BakedVolumePart() noexcept;
    BakedVolumePart(BakedVolumePart&&) noexcept = default;
    BakedVolumePart& operator=(BakedVolumePart&&) noexcept = default;

    // 모든 층의 byte다. 색인은 넣지 않는다.
    uint64 LayerBytes() const noexcept;

    // 이 몫을 저장할 Level의 번호다(BakeExtractResult::publishLevels).
    uint32 level = 0;
    // 그 자료 안의 항목 키다. 그 Level 자신의 몫이면 비고, 주 Level에 배치한 인스턴스의 몫이면 그
    // 인스턴스다.
    Guid levelInstance;
    // 주 Level의 몫이다. 거친 벽돌이 모두 있고 색인을 함께 저장한다(BakedVolumeParts).
    bool isMain = false;
    uint32 brickCount = 0;
    // 벽돌을 놓은 atlas의 축마다 벽돌 수다. 벽돌은 x, y, z 순으로 채운다.
    IntVec3 atlasBricks;
    // 벽돌마다의 색인 칸이다. 주 Level의 몫은 비어 있다.
    Array<IntVec3> brickCells;

    Array<uint8> ambientVector;
    Array<uint8> shCoefficients[VolumeLightmapShLayerCount];
    // 하늘 층이 없으면 비어 있다.
    Array<uint8> skyBentNormal;
    Array<uint8> directionalLightShadowing;
};

} // namespace rocks
