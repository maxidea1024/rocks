#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

// voxel 페이지 하나에 voxel화할 지형 조각이다(Docs/Design/Renderer 45.2.12절 TNR1d3c): component
// 하나의 subsection 하나에서 그 페이지와 겹치는 LOD 칸의 직사각형이다. GPU는 조각마다 dispatch
// 하나를 넣고 스레드마다 칸 하나(삼각형 둘)를 voxel화한다. AppendTerrainVoxelPatches가 만든다.
//
// 칸 (i, j)의 정점은 local (subsectionOrigin + (i, j) × quadSize)이고, 그 높이는 heightmap mip의
// texel floor((i, j) × quadSize × texelScale + texelBias)다(정점 셰이더의 morph 없는 정수 LOD와
// 같다).
struct TerrainVoxelPatch {
    // component local → brick voxel 좌표와 atlas 안 brick 원점 texel이다.
    VoxelLocalToVoxel localToVoxel;
    IntVec3 brickOrigin;
    // 읽을 heightmap mip(LOD − 스트리밍으로 빠진 mip 수, 0 이상)이다.
    uint32 mip = 0;
    // subsection 원점의 local x·y와 LOD 칸 하나의 local 폭(칸 단위)이다.
    Vec2 subsectionOrigin;
    float quadSize = 1.0f;
    Vec2 texelScale;
    Vec2 texelBias;
    // 첫 칸과 칸 수다(subsection 안 LOD 칸 — 칸 수는 1 이상).
    IntVec2 firstQuad{};
    IntVec2 quadCount{};
};

} // namespace rocks::render
