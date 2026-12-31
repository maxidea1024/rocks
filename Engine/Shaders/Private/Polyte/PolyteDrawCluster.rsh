// 보이는 cluster 목록의 항목을 읽는다(Docs/Design/Polyte 5.4.2절, 배치는 Shared/PolyteCullLayout.h).
// polyteVisibleRead를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"

// 보이는 cluster 하나다.
struct PolyteDrawCluster {
    // GPU Scene 행, culling 후보의 플래그, view 번호다.
    uint row;
    uint flags;
    uint view;
    // 붙임 번호 + 1이다(0이면 붙임에 속하지 않는다).
    uint attachment;
    uint place;
};

// place는 목록의 자리(0부터)다.
PolyteDrawCluster LoadPolyteDrawCluster(uint place) {
    const uint3 words = polyteVisibleRead.Load3(place * (PolyteItemWords * 4u));
    PolyteDrawCluster result;
    result.row = words.x & PolyteRowMask;
    result.flags = words.x & ~PolyteRowMask;
    result.place = words.y;
    result.view = words.z & PolyteItemViewMask;
    result.attachment = (words.z >> PolyteItemAttachmentShift) & PolyteItemAttachmentMask;
    return result;
}
