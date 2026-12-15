#pragma once

#include <Core/Containers/Array.h>

// 천 LOD 하나의 최대 거리 구속이다(Docs/Design/ClothSimulation 9.6.5절 — UE
// FPBDSphericalConstraint). 동적 입자를 skin 위치 중심 구(반지름 = MaxDistance map × 배율) 안에
// 둔다.
namespace rocks {

struct ClothMaxDistanceConstraint {
    // LOD 정점 수와 길이가 같은 MaxDistance map이 있어 켜졌는가다(AddCloth 때 정한다).
    bool enabled = false;
    // 천 데이터의 MaxDistance map 값(cm, LOD 안 번호)이다. 켜지지 않았으면 nullptr이다.
    const Array<float>* radii = nullptr;
};

} // namespace rocks
