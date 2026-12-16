#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Cloth/ClothCollisionBox.h>
#include <Cloth/ClothCollisionConnection.h>
#include <Cloth/ClothCollisionConvex.h>
#include <Cloth/ClothCollisionSphere.h>

namespace rocks {

// 천 하나의 충돌 형상 원천이다(UE FClothCollisionData + UsedBoneIndices — Docs/Design/
// ClothSimulation 11.2.1절). physics asset에서 ExtractClothCollision으로 채우고
// ClothSolver::AddCloth에 넘긴다. AddCloth가 형상 목록을 복사해 만들므로 이 값은 그 호출이 끝날
// 때까지만 살면 된다.
//
// 사용 예:
//   ClothCollisionData collision(allocator);
//   (void)ExtractClothCollision(physicsAsset, &package, meshBoneNames, rootBoneScale, collision);
//   auto cloth = solver.AddCloth(clothingData, frame, &collision);
struct ClothCollisionData {
    explicit ClothCollisionData(Allocator& allocator) noexcept
        : spheres(allocator), connections(allocator), boxes(allocator), convexes(allocator),
          usedBones(allocator) {
    }

    // 구다. 연결 끝인 구는 캡슐에만 쓰인다.
    Array<ClothCollisionSphere> spheres;
    // 구 둘을 잇는 캡슐이다.
    Array<ClothCollisionConnection> connections;
    // 상자다.
    Array<ClothCollisionBox> boxes;
    // convex다(11.5.8절 — UE 쿠킹 Chaos convex의 면·점).
    Array<ClothCollisionConvex> convexes;
    // body 번호마다 메시 뼈 번호다(frame boneTransforms 번호 — 메시에 없는 뼈면 −1).
    Array<int32> usedBones;
    // 메시 기준 pose 0번 뼈 scale의 X다(UE RootBoneScale). 형상 배율에 곱한다(11.2.3절).
    double rootBoneScale = 1.0;
};

} // namespace rocks
