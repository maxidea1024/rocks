#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

#include "ClothStiffness.h"

// 천 LOD 하나의 면적(축 spring) 구속 묶음이다(Docs/Design/ClothSimulation 9.4.3절, UE
// FPBDAxialSpringConstraints). 구속마다 입자 하나와 맞은편 변 위 점(bary) 사이 길이를 지킨다.
namespace rocks {

struct ClothAreaConstraints {
    explicit ClothAreaConstraints(Allocator& allocator) noexcept
        : particles(allocator), barys(allocator), restLengths(allocator),
          stiffnessIndices(allocator) {
    }

    // 천 설정이 이 구속을 켰는가다(AddCloth 때 정한다).
    bool enabled = false;
    // 구속마다 solver 입자 번호 셋(i1, i2, i3)이다. 점 = (x_i2 − x_i3) × bary + x_i3다.
    Array<uint32> particles;
    Array<float> barys;
    Array<float> restLengths;
    // 구속마다 강성 표 번호다(표가 1칸이면 비어 있다).
    Array<uint8> stiffnessIndices;
    ClothStiffness stiffness;
};

} // namespace rocks
