#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Grass/TerrainGrassLayout.h>

namespace rocks {

struct TerrainGrassEntry;
struct TerrainGrassPatch;

// grass의 거리를 재는 지형 공간의 자리와 상자다.

// 행 우선 번호 index인 구역의 칸이다.
IntVec2 GrassSectionAt(const TerrainGrassLayout& layout, usize index) noexcept;

// 지형 component의 (0, 0) 정점(높이 0)의 지형 공간 위치다.
Vec3d GrassOrigin(const TerrainGrassEntry& entry, const Vec3d& scale) noexcept;

// component를 한 변 perSide칸으로 나눈 at 칸이 차지하는 지형 공간의 상자다. 높이는 component
// 전체의 것이다.
Box<double> GrassBox(const TerrainGrassEntry& entry, const Vec3d& scale, int32 perSide,
                     IntVec2 at) noexcept;

Box<double> GrassSectionBox(const TerrainGrassEntry& entry, const TerrainGrassPatch& patch,
                            usize section) noexcept;

// box까지의 거리 가운데 가장 가까운 것이다. views가 비었으면 double의 가장 큰 값이다.
double GrassDistance(const Box<double>& box, Span<const Vec3d> views) noexcept;

} // namespace rocks
