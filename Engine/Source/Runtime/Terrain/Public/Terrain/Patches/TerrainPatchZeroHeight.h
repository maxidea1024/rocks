#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치의 높이 0이 놓이는 자리다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTextureHeightPatchZeroHeightMeaning).
ROCKS_ENUM()
enum class TerrainPatchZeroHeight : uint8 {
    // 패치의 높이다. 패치를 위로 옮기면 땅도 올라간다.
    PatchZ,
    // 지형 Actor의 높이다. Additive에 맞다.
    TerrainZ,
    // World의 z 0이다.
    WorldZero
};

} // namespace rocks
