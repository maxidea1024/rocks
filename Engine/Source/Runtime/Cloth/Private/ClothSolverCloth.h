#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>

#include "ClothSolverLod.h"

// solver 안 천 하나다(Docs/Design/ClothSimulation 9.2.1절 — UE FClothingSimulationCloth). 천
// LOD마다 입자 구간을 두고, 활성 LOD 하나만 진행한다.
namespace rocks {

struct ClothSolverCloth {
    explicit ClothSolverCloth(Allocator& allocator) noexcept : lods(allocator) {
    }

    // 천 데이터다(solver보다 오래 산다 — sim 메시·map을 복사하지 않는다).
    const ClothingData* data = nullptr;
    // 천 LOD 순서의 LOD들이다.
    Array<ClothSolverLod> lods;
    // SetActiveLod가 정한 LOD와 지난 Step이 진행한 LOD다. 둘이 다르면 다음 Step이 reset한다.
    int32 activeLod = ClothNoLod;
    int32 steppedLod = ClothNoLod;
    // 이번 Step의 천 중력이다(9.2.6절 끝).
    Vec3 gravity{0.0f, 0.0f, 0.0f};
    // 이번 Step의 frame 메시 배율과 최대 거리 배율이다(9.6.2절).
    float meshScale = 1.0f;
    float maxDistanceScale = 1.0f;
    // tether 배율 표에 쓰는 메시 배율과 그때 본 천 설정 tetherScale이다. delta > 0인 첫 Step과
    // tetherScale이 바뀐 Step에서만 frame 값으로 바꾼다(9.6.3절 — UE dirty 규칙).
    float tetherMeshScale = 1.0f;
    ClothWeightedValue observedTetherScale{};
    bool tetherScaleObserved = false;
};

} // namespace rocks
