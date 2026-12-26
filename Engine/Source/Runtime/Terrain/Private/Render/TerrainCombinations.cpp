// 지형 component가 쓰는 조합 머티리얼 고르기다(Docs/Design/Terrain 14.7.1절 — UE
// GetCombinationMaterial L/Private/LandscapeEdit.cpp:583–656).
#include "TerrainCombinationAllocations.h"

#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/Render/TerrainLodMaterials.h>
#include <Terrain/Render/TerrainLodSettings.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

TerrainCombinationSource TerrainCombinationSource::Of(const TerrainComponent& component,
                                                      const TerrainProxy& proxy) noexcept {
    TerrainCombinationSource source;
    source.component = TerrainLodMaterialSource{component.overrideMaterial.asset,
                                                component.perLodOverrideMaterials.View()};
    source.proxy =
        TerrainLodMaterialSource{proxy.terrainMaterial.asset, proxy.perLodOverrideMaterials.View()};
    source.componentHoleMaterial = component.overrideHoleMaterial.asset;
    source.proxyHoleMaterial = proxy.terrainHoleMaterial.asset;
    source.allocations = component.weightmapLayerAllocations.View();
    return source;
}

bool TerrainCombinationSource::HasHoles() const noexcept {
    for (const TerrainWeightmapAllocation& allocation : allocations) {
        if (allocation.layerInfo.asset == EngineTerrainHoleLayerId) {
            return true;
        }
    }

    return false;
}

AssetId TerrainCombinationSource::HoleMaterial() const noexcept {
    if (!HasHoles()) {
        return AssetId{};
    }

    return !componentHoleMaterial.IsNull() ? componentHoleMaterial : proxyHoleMaterial;
}

AssetId TerrainCombinationSource::SurfaceMaterial() const noexcept {
    const AssetId hole = HoleMaterial();
    return !hole.IsNull() ? hole : TerrainLodMaterials::MaterialFor(component, proxy, 0);
}

Result<void> TerrainCombinations::Build(const TerrainCombinationSource& source,
                                        int32 subsectionSizeQuads, NamePool& names) noexcept {
    sources.materials.Clear();
    sources.lodToMaterial.Clear();
    layers.Clear();
    masksHoles = false;
    if (!TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetId holeMaterial = source.HoleMaterial();
    const bool usesHoleMaterial = !holeMaterial.IsNull();
    const int32 lodCount = TerrainLodSettings::MaxLodIndex(subsectionSizeQuads) + 1;
    // 구멍 머티리얼은 LOD 덮어쓰기보다 앞이다. UE는 LOD마다 instance를 두지만 부모와 키가 모두 같아
    // 하나와 같다.
    const TerrainLodMaterialSource single{holeMaterial, {}};
    Result<void> built = usesHoleMaterial
                             ? sources.Build(single, TerrainLodMaterialSource{}, lodCount)
                             : sources.Build(source.component, source.proxy, lodCount);
    if (built) {
        masksHoles = source.HasHoles() && !usesHoleMaterial;
        const auto kind =
            masksHoles ? TerrainCombinationKind::HeightmapHoles : TerrainCombinationKind::Heightmap;
        built = EncodeCombinationAllocations(source.allocations, names, kind, layers);
    }

    if (!built) {
        sources.materials.Clear();
        sources.lodToMaterial.Clear();
        layers.Clear();
        masksHoles = false;
    }

    return built;
}

DerivedAssetRecipeView TerrainCombinations::Recipe(usize index) const noexcept {
    return DerivedAssetRecipeView{TerrainMaterialGeneratorName, sources.materials[index],
                                  layers.View()};
}

} // namespace rocks
