// edit layer를 고칠 수 없는 까닭(Docs/Design/Terrain 8.9.3절).
#include "TerrainLayerBlock.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTarget.h"

#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

TerrainEditBlock TerrainLayerBlock(const TerrainToolTarget& target) noexcept {
    const Result<TerrainEditLayerRefusal> refusal = target.CheckEditLayer();
    if (!refusal) {
        return TerrainEditBlock::NoLayer;
    }

    return TerrainLayerBlockOf(refusal.Value());
}

TerrainEditBlock TerrainLayerBlockOf(TerrainEditLayerRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainEditLayerRefusal::None:
        return TerrainEditBlock::None;
    case TerrainEditLayerRefusal::Hidden:
        return TerrainEditBlock::LayerHidden;
    case TerrainEditLayerRefusal::Locked:
        return TerrainEditBlock::LayerLocked;
    case TerrainEditLayerRefusal::ReservedForSplines:
        return TerrainEditBlock::LayerSplines;
    default:
        return TerrainEditBlock::LayerUnsupported;
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
