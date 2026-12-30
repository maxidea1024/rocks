#include <WorldIntegration/Rendering/TerrainGrassMapEntry.h>

#include <RenderData/RenderTerrainGrassMap.h>

namespace rocks {

Result<void> TerrainGrassMapEntry::Decode(Span<const uint8> pixels) noexcept {
    const render::TerrainGrassMapLayout layout{verts, wanted.weightCount,
                                               wanted.readsPhysicalMaterial};
    return render::DecodeTerrainGrassMap(pixels, layout, result.heights, result.weights,
                                         result.physicalMaterials);
}

void TerrainGrassMapEntry::ClearResult() noexcept {
    result.heights.Clear();
    result.weights.Clear();
    result.physicalMaterials.Clear();
}

} // namespace rocks
