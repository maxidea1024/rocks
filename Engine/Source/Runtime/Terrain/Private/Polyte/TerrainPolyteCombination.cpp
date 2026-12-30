#include "../Render/TerrainCombinationAllocations.h"

#include <Terrain/Polyte/TerrainPolyteCombination.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>

namespace rocks {

Result<void> TerrainPolyteCombination::Build(const TerrainCombinationSource& source,
                                             NamePool& names) noexcept {
    material = source.SurfaceMaterial();
    layers.Clear();
    auto built = EncodeCombinationAllocations(source.allocations, names,
                                              TerrainCombinationKind::Polyte, layers);
    if (!built) {
        material = AssetId{};
        layers.Clear();
    }

    return built;
}

DerivedAssetRecipeView TerrainPolyteCombination::Recipe() const noexcept {
    return DerivedAssetRecipeView{TerrainMaterialGeneratorName, material, layers.View()};
}

} // namespace rocks
