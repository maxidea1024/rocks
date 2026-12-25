// 하드웨어로 그리는 Polyte 삼각형이 버리는 쪽이다(Docs/Design/Polyte 5.5.3절). 파이프라인은 양면으로 그리고, 섹션마다
// 다른 쪽을 VS가 정해 PS가 버린다.
#pragma once

#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 0이면 양면, 1이면 뒷면, 2면 앞면(음수 배율)이다.
static const uint PolyteCullNone = 0u;
static const uint PolyteCullBack = 1u;
static const uint PolyteCullFront = 2u;

// sectionState는 섹션의 상태, clusterFlags는 PolyteDrawCluster.flags, flipped는 음수 배율인가다.
uint PolyteCullSideOf(uint sectionState, uint clusterFlags, bool flipped) {
    const bool twoSided = (sectionState & PolyteSectionTwoSided) != 0u || (clusterFlags & PolyteDrawsTwoSided) != 0u;
    return twoSided ? PolyteCullNone : flipped ? PolyteCullFront : PolyteCullBack;
}

bool PolyteIsCulledSide(uint side, bool isFrontFace) {
    return side == (isFrontFace ? PolyteCullFront : PolyteCullBack);
}
