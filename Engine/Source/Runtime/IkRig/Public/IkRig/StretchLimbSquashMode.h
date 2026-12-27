#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 늘이기 솔버가 사슬을 접을 때 본을 바깥으로 미는 모양이다(UE EStretchLimbSquashMode).
ROCKS_ENUM()
enum class StretchLimbSquashMode : uint8 {
    None,
    // 모든 본을 같은 거리만큼 민다.
    Uniform,
    // 가운데를 크게, 끝을 작게 민다.
    Bulge,
};

} // namespace rocks
