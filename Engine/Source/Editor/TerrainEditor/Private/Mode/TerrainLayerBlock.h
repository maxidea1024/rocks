#pragma once

#include "TerrainEditBlock.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class TerrainToolTarget;

// target의 edit layer를 도구로 고칠 수 없는 까닭이다(Docs/Design/Terrain 8.9.3절). 고칠 수 있으면
// None이고, layer나 주인이 없으면 NoLayer다.
TerrainEditBlock TerrainLayerBlock(const TerrainToolTarget& target) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
