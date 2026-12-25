#pragma once

#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

// 다시 voxel로 만들 메시 영역 하나다(Docs/Design/Renderer 55.5절 RSI3a — VoxelMeshTracker).
struct VoxelMeshChange {
    VoxelBounds bounds;
    // 동적 층의 영역인가다(RenderInstanceMovable — 36.6c절 BW5c).
    bool movable = false;
    // 머티리얼이 읽는 값(머티리얼 배정, 인스턴스 random·custom data)만 바뀌었는가다. 모양은
    // 그대로라 이미 있는 voxel을 계속 써도 된다(VoxelClipmap::MarkStale).
    bool onlyMaterial = false;
};

} // namespace rocks::render
