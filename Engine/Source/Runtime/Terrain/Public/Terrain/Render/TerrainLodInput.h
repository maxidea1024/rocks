#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 component 하나의 LOD 설정 입력이다(Docs/Design/Terrain 3.10.1절). 품질별 값과 보통 값은
// 부르는 쪽이 고른다(TerrainProxy::LodInput). 기본값은 UE 지형 기본값이다.
struct TerrainLodInput {
    float lod0ScreenSize = 0.5f;
    float lod0Distribution = 1.25f;
    float lodDistribution = 3.0f;
    float lodBlendRange = 0.1f;
    // 세 값이 품질별 값이면 참이다(배율 콘솔 변수를 곱하지 않는다 — UE bUseScalableLODSettings).
    bool scalable = false;
    // 쓸 수 있는 가장 낮은 LOD다(음수는 제한 없음 — UE MaxLODLevel).
    int32 maxLodLevel = -1;
    // component 강제 LOD다(음수는 없음 — UE ForcedLOD).
    int32 forcedLod = -1;
    int32 subsectionSizeQuads = 63;
};

} // namespace rocks
