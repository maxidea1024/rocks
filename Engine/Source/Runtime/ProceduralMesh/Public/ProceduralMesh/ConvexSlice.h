#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// points의 볼록 껍질을 plane으로 잘라 앞쪽(거리 > 0)에 남는 볼록체의 점을 out에 쓴다(UE
// SliceConvexElem — Docs/Design/DynamicMesh 3.6절). 반대쪽은 plane.Flipped()로 다시 부른다. 남는
// 점이 넷보다 적으면 out이 비고 성공이다.
//
// points: 껍질의 꼭짓점. 안쪽 점이 섞여도 된다. 점이 n개면 시간은 최대 n²에 비례한다(껍질 점 수
// 상한 256에 맞춘 함수다).
//
// 오류: 단위가 아닌 평면 법선·유한하지 않은 점은 InvalidArgument, 할당 실패 OutOfMemory. 실패하면
// out은 그대로다. points가 out 안을 가리켜도 된다.
//
// 사용 예:
//   Array<Vec3> piece(allocator);
//   auto sliced = SliceConvexPoints(hull.View(), plane, piece);
ROCKS_PROCEDURALMESH_API Result<void>
SliceConvexPoints(Span<const Vec3> points, const Plane<double>& plane, Array<Vec3>& out) noexcept;

} // namespace rocks
