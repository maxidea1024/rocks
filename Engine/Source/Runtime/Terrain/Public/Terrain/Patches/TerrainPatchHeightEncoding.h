#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 높이 텍스처의 값이 높이를 나타내는 방법이다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTextureHeightPatchEncoding).
ROCKS_ENUM()
enum class TerrainPatchHeightEncoding : uint8 {
    // 값 0–1이 worldSpaceScale(cm)의 범위다. 회색 텍스처에 맞다. 높이 0은 보통 0.5다.
    ZeroToOne,
    // 값이 cm다. float 텍스처에 맞다.
    WorldUnits,
    // 지형 heightmap의 값이다: RGBA8 원본의 R이 위 8 bit, G가 아래 8 bit다.
    NativePackedHeight
};

} // namespace rocks
