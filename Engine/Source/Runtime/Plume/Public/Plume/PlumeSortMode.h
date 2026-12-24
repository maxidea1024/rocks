#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌더러의 입자 정렬 방식이다(UE ENiagaraSortMode — Docs/Design/Plume 10.9절).
ROCKS_ENUM()
enum class PlumeSortMode : uint8 {
    // 정렬하지 않는다.
    None = 0,
    // 카메라 near 평면까지 깊이로 정렬한다.
    ViewDepth = 1,
    // 카메라 원점까지 거리로 정렬한다.
    ViewDistance = 2,
    // custom sorting binding 값의 오름차순이다(큰 값이 위에 그려짐).
    CustomAscending = 3,
    // custom sorting binding 값의 내림차순이다.
    CustomDescending = 4,
};

} // namespace rocks
