#pragma once

#include <Terrain/Splines/TerrainSplinePointValues.h>

namespace rocks {

// 있는 점에서 새 점을 만들 때 물려받지 않는 값을 처음 값으로 돌린다(Docs/Design/Terrain 8.13.8절):
// 메시와 그 배율, 메시가 있는 점만 쓰는 칠과 높이 옵션이다. 폭과 감쇠, 회전은 그대로다(UE
// bCopyMeshToNewControlPoint가 꺼진 것).
//
// 사용 예:
//   TerrainSplinePointValues values = network.points[selected];
//   ClearTerrainSplinePointMesh(values);
//   auto made = edit.AddPoint(values);
inline void ClearTerrainSplinePointMesh(TerrainSplinePointValues& values) noexcept {
    const TerrainSplinePointValues fresh;
    values.layerName = fresh.layerName;
    values.raisesTerrain = fresh.raisesTerrain;
    values.lowersTerrain = fresh.lowersTerrain;
    values.meshOffset = fresh.meshOffset;
    values.meshScale = fresh.meshScale;
    values.mesh = fresh.mesh;
}

} // namespace rocks
