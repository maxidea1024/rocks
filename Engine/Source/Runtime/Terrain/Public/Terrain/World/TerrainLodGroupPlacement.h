#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// LOD 그룹에 들어가는 component의 world 배치다(Docs/Design/Terrain 3.10.2절 — UE
// FLandscapeSectionInfo::GetSectionCenterAndVectors).
struct TerrainLodGroupPlacement {
    // component 중심의 world 위치(cm)다.
    Vec3d center;
    // component 한 변의 world 벡터(cm)다: 로컬 X·Y 축 × componentSizeQuads를 world로 옮긴 값.
    Vec3d axisX;
    Vec3d axisY;
    // component 한 변의 정점 수다(UE GetComponentResolution). 그룹 안에서 같아야 이음매가 맞는다.
    int32 resolution = 0;
};

} // namespace rocks
