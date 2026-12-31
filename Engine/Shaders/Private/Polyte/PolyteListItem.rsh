// 간접 그리기 하나가 그리는 cluster 목록의 항목을 찾는다(Docs/Design/Polyte 5.8절). 상수 PolyteListDrawConstants와,
// polyteBinStateRead를 선언하는 파라미터 묶음을 먼저 include한다.
//
// root 상수 PolyteListDraw의 polyteListDrawControl.x가 목록의 줄 번호이고 instance 하나가 목록의 cluster 하나다.
#pragma once

#include "/Engine/Shared/PolyteShadingLayout.h"

// 보이는 목록의 자리다(LoadPolyteDrawCluster).
uint PolyteListVisible(uint instanceId) {
    const uint list = PolyteListDraw.polyteListDrawControl.x;
    const uint first = polyteBinStateRead.Load((list * PolyteBinStateWords + PolyteBinStateStart) * 4u);
    return polyteBinStateRead.Load((first + instanceId) * 4u);
}
