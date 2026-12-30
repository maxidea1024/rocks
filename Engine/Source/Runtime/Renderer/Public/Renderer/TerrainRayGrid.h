#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::render {

// 광선 추적 장면이 지형 component의 LOD 하나에 쓰는 격자다(Docs/Design/RayScene 4.8절). 그 LOD의
// 정점만 있고 정점 버퍼는 없다. 셰이더가 정점 번호에서 subY → subX → y → x 순서로 좌표를 구한다.
//
// 사용 예:
//   Array<uint8> indices(allocator);
//   auto built = BuildTerrainRayGrid(32, 2, indices);
//   // 삼각형 TerrainRayGridTriangles(32, 2)개

// subsection 한 변의 정점 수 sideVertices(2 이상)와 한 변의 subsection 수에서의 정점 수다.
constexpr uint32 TerrainRayGridVertices(uint32 sideVertices, uint32 subsections) noexcept {
    return subsections * subsections * sideVertices * sideVertices;
}

constexpr uint32 TerrainRayGridTriangles(uint32 sideVertices, uint32 subsections) noexcept {
    return subsections * subsections * 2 * (sideVertices - 1) * (sideVertices - 1);
}

// 격자의 index byte들이다(little endian, 32 bit인지는 TerrainUses32BitIndices(정점 수)). 사각형의
// 삼각형과 앞면은 래스터 격자(BuildTerrainSharedGeometry)와 같다. 오류: sideVertices가 2보다
// 작거나 subsections가 0이면 InvalidArgument, 할당 실패(out은 비운다).
ROCKS_RENDERER_API Result<void> BuildTerrainRayGrid(uint32 sideVertices, uint32 subsections,
                                                    Array<uint8>& out) noexcept;

} // namespace rocks::render
