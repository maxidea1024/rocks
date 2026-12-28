#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 점들의 껍질을 물리가 받아들이는지다. 점은 4개 이상 65535개 이하이고 유한해야 하며, 껍질에 부피가
// 있어야 한다. body의 형상은 원소 하나만 잘못되어도 통째로 거부되므로 넣기 전에 가린다.
ROCKS_PROCEDURALMESH_API bool IsUsableCollisionConvex(Span<const Vec3> points) noexcept;

// 실행 중에 만든 점들의 볼록체 원소다. points는 위 검사를 지켜야 한다. 점은 allocator에 복사한다.
// 오류: 할당 실패.
//
// 사용 예:
//   auto hull = MakeCollisionConvexElement(points, shape.elements.GetAllocator());
//   if (!hull) {
//       return Result<void>::Failure(hull.Error());
//   }
ROCKS_PROCEDURALMESH_API Result<BodyShapeElement>
MakeCollisionConvexElement(Span<const Vec3> points, Allocator& allocator) noexcept;

// 충돌 메시에 넣을 만큼 넓은 삼각형인지다. 물리 엔진은 넓이가 0에 가까운 삼각형을 버린다. 유한하지
// 않은 위치가 있으면 거짓이다.
ROCKS_PROCEDURALMESH_API bool HasCollisionArea(const Vec3d& a, const Vec3d& b,
                                               const Vec3d& c) noexcept;

} // namespace rocks
