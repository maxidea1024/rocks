#pragma once

#include <Base/Types.h>

namespace rocks {

// Polyte 메시 격자의 한 축에서 정점이 놓이는 줄 하나다(Docs/Design/Terrain 16.4절). subsection
// 이음매는 자리가 같고 weightmap 좌표가 다른 줄 둘이다.
struct TerrainPolyteLine {
    // 값을 읽는 texel이다(component 영역 안, 메시 LOD의 mip).
    int32 texel = 0;
    // skirt 줄이면 기울기를 재는 한 칸 안쪽 texel이고, 아니면 texel과 같다.
    int32 innerTexel = 0;
    // 자리마다의 번호다. 이음매의 두 줄은 같다.
    int32 place = 0;
    // component 안의 자리다(LOD 0의 quad). skirt 줄은 component의 밖이다.
    float quads = 0.0f;
    // weightmap 자리 안의 정규 좌표다. skirt 줄은 가장자리의 값이다.
    float weightmap = 0.0f;
    bool isSkirt = false;
    // 다음 줄과 quad를 이루는지다. 이음매의 앞 줄과 마지막 줄은 아니다.
    bool startsCell = false;
};

} // namespace rocks
