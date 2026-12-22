#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더 자료 처리 한 번(TerrainWorldRenderData::Process)의 결과 수다(Docs/Design/Terrain 3.10.3절).
// 예약이 없으면 모두 0이다.
//
// - builtProxies: heightmap과 weightmap을 모두 다시 만든 proxy 수.
// - builtHeightmaps: 그때 만든 공유 텍스처 수.
// - builtComponents: 그때 자리를 받은 component 수.
// - updatedComponents: 자기 영역만 갱신한 component 수.
// - skippedComponents: 편집 소스나 병합 결과가 없어 건너뛴 component 수.
// - weightProxies: weightmap만 다시 만든 proxy 수(14.7.2절).
// - builtWeightmaps: 새로 만든 weightmap 텍스처 수(proxy를 모두 만들 때도 센다).
// - replacedWeights: weightmap만 다시 만들 때 새 묶음을 받은 component 수.
// - updatedWeightmaps: 내용만 갱신한 weightmap 텍스처 수.
// - updatedWeights: 그렇게 갱신한 component 수.
struct TerrainRenderDataOutcome {
    uint32 builtProxies = 0;
    uint32 builtHeightmaps = 0;
    uint32 builtComponents = 0;
    uint32 updatedComponents = 0;
    uint32 skippedComponents = 0;
    uint32 weightProxies = 0;
    uint32 builtWeightmaps = 0;
    uint32 replacedWeights = 0;
    uint32 updatedWeightmaps = 0;
    uint32 updatedWeights = 0;
};

} // namespace rocks
