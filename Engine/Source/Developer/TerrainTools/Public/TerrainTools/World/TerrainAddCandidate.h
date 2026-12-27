#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// component를 더할 수 있는 빈 칸 하나다(Docs/Design/Terrain 7.9.3절 — UE FLandscapeAddCollision).
struct TerrainAddCandidate {
    static constexpr usize CornerCount = 4;

    // 칸 키(sectionBase / component quad 수)다.
    IntVec2 key;

    // 네 모서리의 자리다(지형 좌표 — x와 y는 quad, z는 로컬 높이). 번호는 (작은 x, 작은 y),
    // (큰 x, 작은 y), (작은 x, 큰 y), (큰 x, 큰 y) 순이다.
    Vec3d corners[CornerCount];
};

} // namespace rocks
