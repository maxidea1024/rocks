#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 새 지형의 놓인 자리와 component 수다(Docs/Design/Terrain 7.9.4절). New 도구가 테두리와 gizmo
// 끌기로 바꾸는 값이고, TerrainToolSettings의 같은 이름 필드와 뜻이 같다.
struct TerrainNewPlacement {
    IntVec2 componentCount{1, 1};
    // 가운데의 월드 위치(cm)다.
    Vec3d location;
    // yaw(도)다.
    double rotation = 0.0;
    Vec3d scale{1.0, 1.0, 1.0};
};

} // namespace rocks
