// 보이는 cluster 목록의 항목을 읽는다(Docs/Design/Polyte 5.4.2절, 배치는 Shared/PolyteCullLayout.h).
// polyteVisibleRead를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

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

// 섹션 상태 표의 값을 이 cluster에 맞춘다. clusterFlags는 PolyteDrawCluster.flags다. 그림자를 그릴 때는 그림자를 끈 섹션이
// 숨긴 섹션과 같다. PolyteDrawsFlat이 선 cluster의 변위 섹션과 WPO 섹션은 보통 섹션과 같다(5.7.4절, 9.4.2절).
uint PolyteDrawnSectionState(uint state, uint clusterFlags) {
    const bool noShadow = (clusterFlags & PolyteDrawsShadow) != 0u && (state & PolyteSectionNoShadow) != 0u;
    const uint moves = PolyteSectionDisplaced | PolyteSectionOffsets;
    const bool flat = (clusterFlags & PolyteDrawsFlat) != 0u && (state & moves) != 0u;
    const uint drawn = flat ? state & ~(moves | PolyteSectionMaterialRaster) : state;
    return noShadow ? drawn | PolyteSectionHidden : drawn;
}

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
