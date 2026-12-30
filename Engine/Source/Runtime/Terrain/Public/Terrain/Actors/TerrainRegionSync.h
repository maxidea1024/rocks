#pragma once

#include <Base/Types.h>

namespace rocks {

// 등록 때 region을 주인에 맞춘 결과다(Docs/Design/Terrain 2.7절 TN2c1 —
// SyncTerrainRegionWithOwner). copiedFields는 주인 값으로 다시 쓴 공유 속성 수(0이면 이미 맞았다),
// moved는 transform을 고쳤는지다.
struct TerrainRegionSync {
    uint32 copiedFields = 0;
    bool moved = false;
};

} // namespace rocks
