#pragma once

#include <Base/Types.h>

namespace rocks {

// 두 충돌 구를 잇는 캡슐(반경이 다르면 테이퍼드 캡슐)이다(UE FClothCollisionPrim_SphereConnection —
// Docs/Design/ClothSimulation 11.2.1절). 이어진 구는 따로 된 구 형상을 만들지 않는다.
//
// 사용 예:
//   ClothCollisionConnection capsule;
//   capsule.sphere0 = 0;   // ClothCollisionData::spheres 번호
//   capsule.sphere1 = 1;
//
// 두 번호는 spheres 범위 안이고 서로 달라야 하며, 두 구는 같은 body에 붙어야 한다(어기면
// ClothSolver::AddCloth가 InvalidArgument). UE 한쪽 면 평면 법선은 Rocks physics asset이 만들 수
// 없어 두지 않는다.
struct ClothCollisionConnection {
    int32 sphere0 = -1;
    int32 sphere1 = -1;
};

} // namespace rocks
