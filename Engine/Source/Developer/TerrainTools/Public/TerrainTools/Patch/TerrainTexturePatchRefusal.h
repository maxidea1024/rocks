#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 텍스처 패치의 조작(TerrainTexturePatchOps)을 하지 않은 까닭이다(Docs/Design/Terrain 15.9절).
enum class TerrainTexturePatchRefusal : uint8 {
    // 조작을 했다.
    None,
    // 패치가 꺼져 있다.
    Disabled,
    // 지형이나 그 지형의 패치 layer에 붙어 있지 않다(TerrainPatchBinding::Check).
    NotBound,
    // 높이의 소스가 텍스처 에셋이다. 에셋은 고치지 않는다.
    TextureAsset,
    // 지형이나 패치의 scale 또는 패치의 크기가 0이다.
    ZeroSize,
    // 담을 weight가 없다. 지형에 정의 에셋이 있는 칠 layer가 없거나, 그 layer들의 weight 패치가
    // 모두 텍스처 에셋을 쓴다.
    NothingToStore,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
