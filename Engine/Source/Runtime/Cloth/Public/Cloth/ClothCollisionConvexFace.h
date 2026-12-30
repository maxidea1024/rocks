#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 천 충돌 convex의 면 하나다(UE FClothCollisionPrim_ConvexFace — Docs/Design/ClothSimulation
// 11.5.8절). 평면은 UE FPlane(법선, w)이고 바깥 점 p는 법선·p − w > 0이다. 정점 번호는
// ClothCollisionConvex::faceIndices[firstIndex … firstIndex + indexCount − 1]이다.
//
// 사용 예: ExtractClothCollision이 채운다. 직접 만들 때는
//   ClothCollisionConvexFace face;
//   face.normal = Vec3d(0.0, 0.0, 1.0);
//   face.w = 10.0;          // 평면 z = 10
//   face.firstIndex = 0;
//   face.indexCount = 4;
struct ClothCollisionConvexFace {
    // 평면 법선(단위가 아니어도 형상 목록이 정규화한다)과 w다.
    Vec3d normal{0.0, 0.0, 0.0};
    double w = 0.0;
    // 면 정점 번호 구간이다(표면 점 번호를 반시계로 — 법선 기준).
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
};

} // namespace rocks
