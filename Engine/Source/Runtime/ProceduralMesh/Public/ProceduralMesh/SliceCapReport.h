#pragma once

#include <Base/Types.h>

namespace rocks {

// AppendSliceCap이 메운 것과 버린 것의 수다.
struct SliceCapReport {
    // 메운 다각형 수다(구멍은 세지 않는다).
    usize polygons = 0;
    // 메운 다각형에 뚫은 구멍 수다.
    usize holes = 0;
    // 닫히지 않아 버린 줄의 수다. 0이 아니면 자른 메시가 닫혀 있지 않다.
    usize openChains = 0;
    // 삼각형으로 나누지 못해 버린 다각형 수다(서로 겹치거나 꼬인 메시).
    usize failedPolygons = 0;

    // 메우지 못한 자리가 있으면 true다.
    constexpr bool IsIncomplete() const noexcept {
        return openChains != 0 || failedPolygons != 0;
    }
};

} // namespace rocks
