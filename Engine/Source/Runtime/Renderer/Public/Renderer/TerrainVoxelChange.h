#pragma once

#include <Base/Types.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

// 지형 때문에 다시 만들 voxel 영역 하나다(Docs/Design/Renderer 45.2.12절 TNR1d3b —
// TerrainVoxelTracker::Changes). 한 단계가 두 비트에 함께 서지 않는다.
struct TerrainVoxelChange {
    // VoxelClipmap::MarkDirty로 둘 단계의 비트다(표면·머티리얼이 바뀜, 새로 들어오거나 빠짐).
    uint32 dirtyLevels = 0;
    // VoxelClipmap::MarkStale로 둘 단계의 비트다(머티리얼 값만 바뀜).
    uint32 staleLevels = 0;
    VoxelBounds bounds;
};

} // namespace rocks::render
