#pragma once

#include <Base/Types.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

// 지형 때문에 다시 만들 voxel 영역 하나다(Docs/Design/Renderer 45.2.12절 TNR1d3b —
// TerrainVoxelTracker::Changes). 한 단계가 두 비트에 함께 서지 않는다.
struct TerrainVoxelChange {
    // 표면·머티리얼이 바뀌었거나 새로 들어오거나 빠진 단계의 비트다(그림자에도 닿는다).
    uint32 dirtyLevels = 0;
    // 머티리얼 값만 바뀐 단계의 비트다(표면은 그대로라 그림자는 다시 그리지 않는다). 두 비트 모두
    // VoxelClipmap::MarkDirty로 다시 만든다.
    uint32 staleLevels = 0;
    VoxelBounds bounds;
};

} // namespace rocks::render
