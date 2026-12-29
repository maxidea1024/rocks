#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

// 물리가 받아들이는 형상인지 미리 가린다(Docs/Design/DynamicMesh 4.3절). body 하나의 형상은 원소
// 하나만 잘못되어도 통째로 거부되므로, 쓸 수 없는 것은 넣지 않는다. 기준은 물리 엔진의 한계보다
// 조금 넉넉하다.
namespace rocks::detail {

// 볼록체 하나의 점 수다. 상한은 정적 메시의 볼록 충돌(CollisionConvexMaxVertices)과 같다.
inline constexpr usize MinConvexPoints = 4;
inline constexpr usize MaxConvexPoints = 65535;

// 물리 엔진이 버리지 않을 만큼 넓은 삼각형이면 true다.
bool HasArea(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept;

// 넓이가 있는 삼각형이 하나라도 있으면 true다. 번호와 위치는 온전해야 한다.
ROCKS_PROCEDURALMESH_API bool HasSurface(const ProceduralMeshSection& section) noexcept;

// 점들이 유한하고 껍질에 부피가 있으면 true다. 한 점·한 줄·한 평면에 모인 점들은 아니다.
ROCKS_PROCEDURALMESH_API bool IsSolidConvex(Span<const Vec3> points) noexcept;

} // namespace rocks::detail
