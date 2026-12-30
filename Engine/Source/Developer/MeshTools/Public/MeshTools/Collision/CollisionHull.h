#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>

// convex 충돌 형상의 삼각형이다(Docs/Design/MeshEditor 16.2절 3). 충돌 자료는 삼각형을 비워도
// 되므로(MeshAnimationAssets 4.8절 3) 그리거나 저장할 때 점에서 다시 구한다.
namespace rocks {

// points의 convex hull 삼각형을 triangles에 채운다(앞 내용은 버린다). 값은 points의 번호이고 앞면이
// 바깥이다. 부피가 없거나 유한하지 않으면 거짓이고 triangles는 빈다. 계산은 첫 점을 원점으로 한
// float로 한다.
//
// 사용 예:
//   auto built = BuildCollisionHullTriangles(hull.vertices.View(), hull.indices);
//
// 오류: 할당 실패 OutOfMemory(triangles는 빈다).
ROCKS_MESHTOOLS_API Result<bool> BuildCollisionHullTriangles(Span<const Vec3d> points,
                                                             Array<uint32>& triangles) noexcept;

// geometry에 삼각형이 없으면 구해 넣는다. 이미 있으면 그대로 두고 참이다. 결과와 오류는
// BuildCollisionHullTriangles와 같다.
ROCKS_MESHTOOLS_API Result<bool> CompleteCollisionHull(ConvexGeometry& geometry) noexcept;

} // namespace rocks
