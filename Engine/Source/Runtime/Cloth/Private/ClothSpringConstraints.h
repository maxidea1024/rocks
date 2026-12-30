#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

#include "ClothStiffness.h"

// 천 LOD 하나의 spring 구속 묶음이다(가장자리 또는 굽힘 — Docs/Design/ClothSimulation 9.4.3절, UE
// FPBDSpringConstraints). 색칠 순서로 늘어놓은 입자 쌍과 기준 길이, weight map 표 번호를 가진다.
namespace rocks {

struct ClothSpringConstraints {
    explicit ClothSpringConstraints(Allocator& allocator) noexcept
        : particles(allocator), restLengths(allocator), stiffnessIndices(allocator) {
    }

    // 천 설정이 이 구속을 켰는가다(AddCloth 때 정한다).
    bool enabled = false;
    // 구속마다 solver 입자 번호 둘(작은 번호 먼저)이다.
    Array<uint32> particles;
    Array<float> restLengths;
    // 구속마다 강성 표 번호다(표가 1칸이면 비어 있다).
    Array<uint8> stiffnessIndices;
    ClothStiffness stiffness;
};

} // namespace rocks
