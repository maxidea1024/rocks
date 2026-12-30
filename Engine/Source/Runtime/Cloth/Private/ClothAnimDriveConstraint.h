#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

#include "ClothStiffness.h"

// 천 LOD 하나의 anim drive 구속이다(Docs/Design/ClothSimulation 9.6.7절 — UE
// FPBDAnimDriveConstraint). 동적 입자를 skin 위치 쪽으로 당기고 skin 속도와의 상대 변위를 줄인다.
namespace rocks {

struct ClothAnimDriveConstraint {
    explicit ClothAnimDriveConstraint(Allocator& allocator) noexcept
        : stiffnessIndices(allocator), dampingIndices(allocator) {
    }

    // 천 설정이 이 구속을 켰는가다(AddCloth 때 정한다).
    bool enabled = false;
    // 강성·감쇠 PBD 표와 입자마다(LOD 안 번호) 표 번호다(표가 1칸이면 비어 있다).
    ClothStiffness stiffness;
    ClothStiffness damping;
    Array<uint8> stiffnessIndices;
    Array<uint8> dampingIndices;
};

} // namespace rocks
