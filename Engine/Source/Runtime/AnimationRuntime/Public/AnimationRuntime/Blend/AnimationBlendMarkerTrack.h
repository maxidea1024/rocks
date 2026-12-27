#pragma once

#include <Base/Types.h>

namespace rocks {

// 애니메이션 블렌드의 클립 하나가 가진 동기 마커다(AnimationBlendMarkers::tracks).
struct AnimationBlendMarkerTrack {
    // AnimationBlendMarkers::seconds의 첫 번호와 수다. 수가 0이면 마커로 맞추지 않는 클립이다.
    uint32 first = 0;
    uint32 count = 0;
    // 공통 순서에서 첫 마커의 자리다. 공통 순서가 [L, R]이고 첫 마커가 R이면 1이다.
    uint32 phase = 0;
};

} // namespace rocks
