#pragma once

#include <Base/Types.h>

namespace rocks {

// 텍스처 패치의 Inspector 단추가 하는 일이다(Docs/Design/Terrain 15.11절). 하는 일은
// TerrainTexturePatchOps의 같은 이름의 함수다.
enum class TerrainPatchAction : uint8 {
    ReinitializeHeight,
    ReinitializeWeights,
    SnapToTerrain
};

} // namespace rocks
