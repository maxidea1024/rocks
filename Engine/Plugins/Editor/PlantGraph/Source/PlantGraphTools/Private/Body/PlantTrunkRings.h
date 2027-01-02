#pragma once

#include "PlantTrunkMeshing.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::plant {

// 고리 하나다. 정점은 이음매의 것까지 divisions + 1개다.
struct PlantTrunkRing {
    Vec3 position;
    float radius = 0.0f;
    float lengthFromRoot = 0.0f;
    uint32 point = 0;
    uint32 divisions = 0;
};

// 가지 하나의 고리들이다.
struct PlantTrunkRings {
    usize first = 0;
    usize count = 0;
    // 끝을 막는 고리가 더 있는지다. 그 고리는 목록에 없다.
    bool isCapped = false;
};

// 끝을 막는 고리의 수다.
inline constexpr uint32 PlantCapRings = 3;

// 가지마다 놓을 고리를 rings에 잇고, 수를 세어 mesh의 구간과 배열의 길이를 정한다. 메시가 없는
// 가지의 고리는 0개다. 오류: 정점이 PlantTrunkMesh::MaxVertices를 넘으면 CapacityExceeded, 할당
// 실패.
Result<void> PlanTrunkRings(const PlantTrunkMeshInputs& inputs, Array<PlantTrunkRing>& rings,
                            Array<PlantTrunkRings>& branches, PlantTrunkMesh& mesh) noexcept;

} // namespace rocks::plant
