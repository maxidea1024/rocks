#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치가 읽는 channel이다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTexturePatchTextureChannel). 회색 텍스처는 세 색 channel이 같다.
ROCKS_ENUM()
enum class TerrainPatchTextureChannel : uint8 {
    Red,
    Green,
    Blue,
    Alpha,
    Luminance
};

} // namespace rocks
