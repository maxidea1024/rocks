#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Cloth/ClothCollisionConvexFace.h>

namespace rocks {

// 천 충돌 convex 하나다(UE FClothCollisionPrim_Convex — Docs/Design/ClothSimulation 11.5.8절). 값은
// body 뼈 공간(cm)이고 UE 쿠킹이 만드는 Chaos convex의 면·점과 같다. 기준 위치·회전은 UE 기본값(0·
// 항등)이라 두지 않는다. 형상 목록은 평면에만 컴포넌트 배율을 곱한다(UE 그대로 — 11.5.9절).
//
// 사용 예: ExtractClothCollision이 physics asset convex 원소에서 채운다.
struct ClothCollisionConvex {
    explicit ClothCollisionConvex(Allocator& allocator) noexcept
        : faces(allocator), faceIndices(allocator), surfacePoints(allocator) {
    }

    // 붙는 body 번호다(ClothCollisionData::usedBones 번호 — ClothCollisionSphere::bone과 같은 뜻).
    int32 bone = -1;
    // 면이다(평면·정점 번호 구간).
    Array<ClothCollisionConvexFace> faces;
    // 모든 면의 정점 번호다(surfacePoints 번호).
    Array<int32> faceIndices;
    // 표면 점이다(cm).
    Array<Vec3d> surfacePoints;
};

} // namespace rocks
