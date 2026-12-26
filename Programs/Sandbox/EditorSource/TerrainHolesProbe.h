#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace sandbox {

// 구멍 장면이 화면에서 보는 지형 칸 하나다(Docs/Design/Terrain 14.7.4절).
struct TerrainHolesProbe {
    // 지형 칸(quad) 좌표다.
    rocks::IntVec2 quad;
    // 칸 가운데의 화면 자리다. 화면 가운데가 (0, 0)이고 x 1이 오른쪽 끝, y도 가로 절반을 1로 재며
    // 위가 +다.
    double screenX = 0.0;
    double screenY = 0.0;
    // 카메라 광선이 지형을 지나갔는지다(충돌이 본 구멍).
    bool hole = false;
};

} // namespace sandbox
