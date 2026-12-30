// 높이 한 장을 지형에 넣기(Docs/Design/Terrain 8.9.8절 TN7g2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainImageImport.h"

#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainHeightImport.h>

namespace rocks {

Result<IntRect> ImportTerrainHeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                                     const TerrainHeightImage& image,
                                     const TerrainImportPlacement& placement,
                                     TerrainChangeSink& sink) noexcept {
    const TerrainImageImport import{.world = world,
                                    .terrain = terrainGuid,
                                    .layer = layerGuid,
                                    .sink = sink,
                                    .merge = TerrainMergeKind::Heightmap,
                                    .kind = StringView("heights")};
    return import.Apply(image, placement,
                        [&](const TerrainWorldEdit& edit, const IntRect& rect) noexcept {
                            return TerrainLayerHeights::Read(edit, layerGuid, rect, false);
                        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
