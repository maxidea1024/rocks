#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTethers.h>

#include "ClothStiffness.h"
#include "ClothWeightTable.h"

// 천 LOD 하나의 장거리 부착(tether) 구속이다(Docs/Design/ClothSimulation 9.6절 — UE
// FPBDLongRangeConstraints). 동적 입자를 고정 입자에서 기준 길이 × 배율보다 멀어지지 않게
// substep마다 한 번 당긴다.
namespace rocks {

struct ClothTetherConstraints {
    explicit ClothTetherConstraints(Allocator& allocator) noexcept
        : stiffnessIndices(allocator), scaleIndices(allocator) {
    }

    // 천 설정이 이 구속을 켰는가다(AddCloth 때 정한다).
    bool enabled = false;
    // 천 데이터 LOD sim 메시의 tether 목록이다(geodesic 또는 euclidean — 천 데이터는 solver보다
    // 오래 산다). 켜지지 않았으면 nullptr이다.
    const ClothTethers* tethers = nullptr;
    // 강성 표와 입자마다(LOD 안 번호) 표 번호다(표가 1칸이면 비어 있다).
    ClothStiffness stiffness;
    Array<uint8> stiffnessIndices;
    // 배율 표와 입자마다 표 번호다.
    ClothWeightTable scale;
    Array<uint8> scaleIndices;
};

} // namespace rocks
