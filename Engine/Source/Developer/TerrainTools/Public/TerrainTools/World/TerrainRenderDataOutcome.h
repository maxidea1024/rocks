#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더 자료 처리 한 번(TerrainWorldRenderData::Process)의 결과 수다(Docs/Design/Terrain 3.10.3절).
// 예약이 없으면 모두 0이다.
//
// - builtProxies: heightmap 배치와 텍스처를 모두 다시 만든 proxy 수.
// - builtHeightmaps: 그때 만든 공유 텍스처 수.
// - builtComponents: 그때 자리를 받은 component 수.
// - updatedComponents: 자기 영역만 갱신한 component 수.
// - skippedComponents: 편집 소스나 병합 결과가 없어 건너뛴 component 수.
struct TerrainRenderDataOutcome {
    uint32 builtProxies = 0;
    uint32 builtHeightmaps = 0;
    uint32 builtComponents = 0;
    uint32 updatedComponents = 0;
    uint32 skippedComponents = 0;
};

} // namespace rocks
