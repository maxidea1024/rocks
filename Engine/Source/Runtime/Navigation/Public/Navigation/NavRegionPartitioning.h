#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// navmesh tile의 걸을 수 있는 영역을 region으로 나누는 방식이다(Docs/Design/Navigation 2.2·2.3절 —
// UE ERecastPartitioning RegionPartitioning·LayerPartitioning, 둘 다 기본 Watershed).
// - Watershed: 거리장 뒤 watershed(rcBuildDistanceField·rcBuildRegions). 다각형이 가장 고르다.
// - Monotone: 단조 분할(rcBuildRegionsMonotone). 가장 빠르지만 길고 가는 다각형이 생긴다.
// - Layers: 겹치지 않는 층 분할(rcBuildLayerRegions). 둘 사이 절충이다.
// UE ChunkyMonotone은 UE가 Recast에 더한 방식이라 없다(4.4절 차이 3).
ROCKS_ENUM()
enum class NavRegionPartitioning : uint8 {
    Watershed,
    Monotone,
    Layers
};

} // namespace rocks
