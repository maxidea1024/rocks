// 칠이 있는 layer 모으기(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPaintedLayers.h"

#include <Terrain/Edit/TerrainComponentEditData.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

Result<void> NotePaintedLayer(const AssetId& layer, Array<AssetId>& layers) noexcept {
    for (const AssetId& known : layers) {
        if (known == layer) {
            return Result<void>::Success();
        }
    }

    return layers.TryPushBack(layer);
}

} // namespace

Result<void> CollectTerrainPaintedLayers(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                         bool isMerged, Array<AssetId>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        const TerrainComponentEditData& data = edit.EditData(index);
        if (isMerged) {
            for (const TerrainMergedWeights& weights : data.merged.weights) {
                if (auto noted = NotePaintedLayer(weights.layerInfo, out); !noted) {
                    return noted;
                }
            }

            continue;
        }

        const TerrainEditLayerData* layer = data.FindLayer(layerGuid);
        if (layer == nullptr) {
            continue;
        }

        for (const TerrainEditLayerWeights& weights : layer->weights) {
            if (auto noted = NotePaintedLayer(weights.layerInfo, out); !noted) {
                return noted;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
