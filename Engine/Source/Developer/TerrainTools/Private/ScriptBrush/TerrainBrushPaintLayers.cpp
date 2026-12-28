// 스크립트 brush가 이름으로 고른 칠 layer(Docs/Design/Terrain 18.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushPaintLayers.h"

#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/World.h>

namespace rocks {

AssetId FindTerrainBrushPaintLayer(World& world, const TerrainInfo& info,
                                   StringView name) noexcept {
    const NamePool* const pool = world.Objects().Names();
    if (pool == nullptr) {
        return {};
    }

    auto known = pool->TryFind(name);
    const TerrainInfoLayer* const layer =
        known && !known.Value().IsNone() ? info.FindLayer(known.Value()) : nullptr;
    return layer != nullptr ? layer->layerInfo : AssetId{};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
