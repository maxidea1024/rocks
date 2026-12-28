#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderIds.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

// 지형 행 하나를 마지막으로 voxel 대상으로 본 값이다(Docs/Design/Renderer 45.2.12절 TNR1d3b —
// TerrainVoxelTracker가 행마다 둔다). voxel 결과를 바꾸는 값만 갖는다: 그림자 설정처럼 결과와
// 무관한 값이 바뀌어도 같다.
struct TerrainVoxelRow {
    // --- 모든 단계가 함께 쓰는 값 ---
    VoxelBounds bounds;
    Mat4d localToWorld;
    IntVec2 sectionBase{};
    uint32 componentSizeQuads = 0;
    uint32 subsectionSizeQuads = 0;
    uint32 numSubsections = 0;
    RenderTextureRef heightmap;
    Vec4 heightmapScaleBias;
    uint32 heightmapRevision = 0;
    // 구멍의 내용 번호다. 구멍은 마스크 머티리얼의 점유를 바꾼다.
    uint32 holeRevision = 0;
    int32 lodBias = 0;
    Vec4 weightmapScaleBias;
    Vec2 weightmapSubsectionOffset;

    // --- 단계마다의 값 ---
    // voxel로 만드는 단계의 비트다. 0이면 나머지 값은 뜻이 없다.
    uint32 levels = 0;
    uint8 lods[VoxelMaxLevels] = {};
    RenderMaterialId materials[VoxelMaxLevels];
    uint64 materialStructures[VoxelMaxLevels] = {};
    uint64 materialValues[VoxelMaxLevels] = {};
};

} // namespace rocks::render
