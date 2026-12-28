#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 다리가 마지막으로 굽었던 방향이다. 다리가 곧게 펴진 프레임에 무릎이 어느 쪽으로 굽을지 이것으로
// 정한다. 0 벡터면 기억이 없다.
struct LimbBendMemory {
    Vec3d bendDirection = Vec3d::Zero();
    // 그때의 hingeAxis × 다리 방향이다. 지금의 값과 견주어 bendDirection을 돌린다.
    Vec3d reference = Vec3d::Zero();
};

} // namespace rocks
