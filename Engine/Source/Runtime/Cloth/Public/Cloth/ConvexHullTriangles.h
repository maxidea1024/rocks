#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 점의 convex hull 삼각형이다. 천 충돌이 쓰는 정확 부호 hull(Docs/Design/ClothSimulation
// 11.5.3절)을 그대로 쓴다. 같은 입력이면 같은 결과다.
namespace rocks {

// points의 convex hull을 삼각형으로 triangles에 채운다(앞 내용은 버린다). 값은 points의 번호이고
// 셋이 삼각형 하나다. 감김은 엔진 메시와 같다(앞면이 바깥). hull 안쪽이나 면 위의 점은 쓰이지
// 않는다.
//
// 부피가 없으면(점이 4개 미만, 한 평면·한 직선·한 점, 유한하지 않은 값) 거짓이고 triangles는 빈다.
//
// 사용 예:
//   Array<uint32> triangles(allocator);
//   auto built = BuildConvexHullTriangles(corners.View(), triangles);
//   if (!built) { return Result<void>::Failure(built.Error()); }
//   if (!built.Value()) { ... }   // 부피 없음
//
// 오류: 할당 실패 OutOfMemory(triangles는 빈다).
ROCKS_CLOTH_API Result<bool> BuildConvexHullTriangles(Span<const Vec3> points,
                                                      Array<uint32>& triangles) noexcept;

} // namespace rocks
