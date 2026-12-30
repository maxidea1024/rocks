#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

#include "ClothStiffness.h"

// 천 LOD 하나의 굽힘 요소(dihedral) 묶음이다(Docs/Design/ClothSimulation 9.5절, UE
// FPBDBendingConstraints). 요소마다 공유 가장자리 (e0, e1)와 맞은편 점 (p, q)의 두 삼각형 사이
// 각도를 rest angle로 당긴다.
namespace rocks {

struct ClothBendingElements {
    explicit ClothBendingElements(Allocator& allocator) noexcept
        : particles(allocator), restAngles(allocator), stiffnessIndices(allocator),
          bucklingIndices(allocator), buckled(allocator) {
    }

    // 천 설정이 이 구속을 켰는가다(AddCloth 때 정한다).
    bool enabled = false;
    // 요소마다 solver 입자 번호 넷(e0, e1, p, q — e0 < e1)이다.
    Array<uint32> particles;
    // 요소마다 rest angle(라디안, [−π, π])이다.
    Array<float> restAngles;
    // 요소마다 굽힘·buckling 강성 표 번호다(표가 1칸이면 비어 있다).
    Array<uint8> stiffnessIndices;
    Array<uint8> bucklingIndices;
    // 요소마다 이번 substep에 buckled인가다(init이 정한다 — 0 또는 1).
    Array<uint8> buckled;
    ClothStiffness stiffness;
    ClothStiffness bucklingStiffness;
    // 이번 substep의 buckling 비율([0, 1])이다.
    float bucklingRatio = 0.0f;
};

} // namespace rocks
