#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치의 alpha가 어디에 있는지다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTexturePatchAlphaSourceMode).
ROCKS_ENUM()
enum class TerrainPatchAlphaSourceKind : uint8 {
    // 없다. alpha는 어디나 1이다.
    None,
    // 따로 고른 텍스처 에셋이다. 고르지 않았으면 None과 같다.
    TextureAsset,
    // 값을 읽는 텍스처의 다른 channel이다.
    SourceTextureChannel
};

} // namespace rocks
