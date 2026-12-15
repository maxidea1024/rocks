#pragma once

#include <Base/Types.h>

namespace rocks {

// World 병합 처리 한 번(TerrainWorldMerge::Process)의 결과 수다(Docs/Design/Terrain 2.7절 TN2d1
// 세부). 예약이 없으면 모두 0이다.
//
// - heightComponents: 높이를 병합한 component 수.
// - normalComponents: 법선을 다시 쓴 component 수(높이를 바꾼 component의 이웃 첫 줄 포함).
// - weightComponents: weight를 병합한 component 수.
// - allocationComponents: weightmap 배치 필드(weightmapLayerAllocations)를 쓴 component 수.
struct TerrainMergeOutcome {
    uint32 heightComponents = 0;
    uint32 normalComponents = 0;
    uint32 weightComponents = 0;
    uint32 allocationComponents = 0;
};

} // namespace rocks
