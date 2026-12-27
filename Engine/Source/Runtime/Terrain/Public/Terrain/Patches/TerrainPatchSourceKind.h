#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치의 높이나 weight가 어디에 있는지다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTexturePatchSourceMode).
ROCKS_ENUM()
enum class TerrainPatchSourceKind : uint8 {
    // 없다. 그 종류는 지형을 바꾸지 않는다.
    None,
    // 컴포넌트가 갖는 데이터다(TerrainPatchData, 15.9절).
    Internal,
    // 텍스처 에셋이다. 에셋을 고르지 않았으면 None과 같다.
    TextureAsset
};

} // namespace rocks
