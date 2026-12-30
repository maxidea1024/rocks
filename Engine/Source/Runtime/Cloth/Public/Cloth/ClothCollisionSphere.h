#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 천 충돌 구 하나다(UE FClothCollisionPrim_Sphere — Docs/Design/ClothSimulation 11.2.1절). 캡슐·
// 테이퍼드 캡슐은 구 둘과 연결(ClothCollisionConnection)로 적는다. 값은 body 뼈 공간(cm)이다.
//
// 사용 예: ExtractClothCollision이 physics asset에서 채운다. 직접 만들 때는
//   ClothCollisionSphere sphere;
//   sphere.bone = 0;            // data.usedBones[0]의 뼈에 붙는다
//   sphere.radius = 8.0f;
//   sphere.localPosition = Vec3d(0.0, 0.0, 12.0);
struct ClothCollisionSphere {
    // 붙는 body 번호다(ClothCollisionData::usedBones 번호). usedBones 범위 밖이면 뼈 없이 컴포넌트
    // 공간에 놓인다(UE GetMappedBoneIndex 거짓 갈래).
    int32 bone = -1;
    // 반경이다(cm).
    float radius = 0.0f;
    // 뼈 공간 중심이다(cm).
    Vec3d localPosition{0.0, 0.0, 0.0};
};

} // namespace rocks
