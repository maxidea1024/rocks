#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴포지션 초안에서 세그먼트가 있는 자리다(slotTracks의 번호와 그 안의 번호).
struct AnimationCompositionSegmentIndex {
    uint32 track = 0;
    uint32 segment = 0;

    friend bool operator==(const AnimationCompositionSegmentIndex&,
                           const AnimationCompositionSegmentIndex&) = default;
};

} // namespace rocks
