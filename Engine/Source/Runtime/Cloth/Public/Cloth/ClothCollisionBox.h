#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 천 충돌 상자 하나다(UE FClothCollisionPrim_Box — Docs/Design/ClothSimulation 11.2.1절). 값은 body
// 뼈 공간(cm)이다. 형상 목록은 반폭에만 컴포넌트 배율을 곱하고 위치에는 곱하지 않는다(UE 그대로 —
// 11.2.3절).
//
// 사용 예:
//   ClothCollisionBox box;
//   box.bone = 0;
//   box.localRotation = Quatd::Identity();
//   box.halfExtents = Vec3d(10.0, 5.0, 2.0);
struct ClothCollisionBox {
    // 붙는 body 번호다(ClothCollisionData::usedBones 번호 — ClothCollisionSphere::bone과 같은 뜻).
    int32 bone = -1;
    // 뼈 공간 중심(cm)과 회전이다. 회전은 단위 quaternion이어야 한다.
    Vec3d localPosition{0.0, 0.0, 0.0};
    Quatd localRotation = Quatd::Identity();
    // 반폭이다(cm).
    Vec3d halfExtents{0.0, 0.0, 0.0};
};

} // namespace rocks
