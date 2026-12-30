#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// TerrainAddCandidates::RayCast가 맞힌 칸이다.
struct TerrainAddCandidateHit {
    // 맞힌 칸의 번호다(TerrainAddCandidates::At).
    usize index = 0;

    // ray 매개변수다(맞힌 점 = 원점 + distance × 방향). affine 변환은 이 값을 바꾸지 않으므로 월드
    // ray를 지형 좌표로 옮겨 물어도 월드의 거리와 같은 뜻이다.
    double distance = 0.0;

    // 맞힌 자리다(지형 좌표).
    Vec3d position;
};

} // namespace rocks
