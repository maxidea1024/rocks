#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

class StaticMeshLodVertices;

// 식생 메시의 밑동이다(Docs/Design/Foliage 9.5절 — UE LowBoundOriginRadius). 메시 공간 XY에서 땅에
// 닿는 부분을 감싸는 원이고, 낭떠러지 검사와 평균 법선이 쓴다.
struct FoliageFootprint {
    Vec2d center{};
    double radius = 0.0;
};

// 정점 가운데 높이의 아래 10%에 든 것의 x, y 상자에서 가운데와 대각선의 반을 얻는다. 맨 아래
// 정점은 늘 들어가므로 납작한 메시는 전체가 밑동이다. 정점이 없으면 0이다.
//
// 사용 예(타입의 메시를 연 동안):
//   auto vertices = StaticMeshLodVertices::Open(mesh, package, 0);
//   const FoliageFootprint foot = vertices ? MeasureFoliageFootprint(vertices.Value())
//                                          : FoliageFootprint{};
ROCKS_FOLIAGETOOLS_API FoliageFootprint
MeasureFoliageFootprint(Span<const Vec3> positions) noexcept;
ROCKS_FOLIAGETOOLS_API FoliageFootprint
MeasureFoliageFootprint(const StaticMeshLodVertices& vertices) noexcept;

} // namespace rocks
