// 칠 layer의 weight 한 장을 지형에 넣기(Docs/Design/Terrain 8.10.6절 TN8e1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainImageImport.h"
#include "TerrainLayerWeights.h"

#include <TerrainTools/World/TerrainWeightImport.h>

namespace rocks {

Result<IntRect> ImportTerrainWeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                                     const AssetId& layerInfo, const TerrainWeightImage& image,
                                     const TerrainImportPlacement& placement,
                                     TerrainChangeSink& sink) noexcept {
    if (layerInfo.IsNull()) {
        return Result<IntRect>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainImageImport import{.world = world,
                                    .terrain = terrainGuid,
                                    .layer = layerGuid,
                                    .sink = sink,
                                    .merge = TerrainMergeKind::Weightmap,
                                    .kind = StringView("weights")};
    return import.Apply(image, placement,
                        [&](const TerrainWorldEdit& edit, const IntRect& rect) noexcept {
                            return TerrainLayerWeights::Read(edit, layerGuid, layerInfo, rect);
                        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
