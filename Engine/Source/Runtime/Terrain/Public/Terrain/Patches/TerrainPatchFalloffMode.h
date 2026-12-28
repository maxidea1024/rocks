#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치의 가장자리 모양이다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTexturePatchFalloffMode).
ROCKS_ENUM()
enum class TerrainPatchFalloffMode : uint8 {
    // 사각형에 꽉 차는 원이다. 원 밖은 바꾸지 않는다.
    Circle,
    // 사각형이고, 감쇠하는 모서리가 둥글다.
    RoundedRectangle
};

} // namespace rocks
