// 지형 component가 쓰는 조합 머티리얼 고르기다(Docs/Design/Terrain 14.7.1절 — UE
// GetCombinationMaterial L/Private/LandscapeEdit.cpp:583–656).
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/Render/TerrainLodMaterials.h>
#include <Terrain/Render/TerrainLodSettings.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSizing.h>

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>

namespace rocks {

namespace {

// 배치의 layer 이름과 weightmap 번호로 레시피 값을 만든다.
Result<void> EncodeCombinationAllocations(Span<const TerrainWeightmapAllocation> allocations,
                                          NamePool& names, bool maskHoles, String& out) noexcept {
    // layers는 leases가 붙든 글을 가리킨다.
    Array<NameLease> leases(out.GetAllocator());
    if (auto reserved = leases.TryReserve(allocations.Size()); !reserved) {
        return reserved;
    }

    Array<TerrainCombinationLayer> layers(out.GetAllocator());
    if (auto reserved = layers.TryReserve(allocations.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainWeightmapAllocation& allocation : allocations) {
        if (allocation.layerName.IsNone()) {
            continue;
        }

        if (allocation.textureIndex < 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto name = names.Acquire(allocation.layerName);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        (void)layers.TryPushBack(TerrainCombinationLayer{
            name.Value().View(), static_cast<uint32>(allocation.textureIndex)});
        (void)leases.TryPushBack(Move(name.Value()));
    }

    return EncodeTerrainMaterialCombination(out.GetAllocator(), layers.View(), maskHoles, out);
}

} // namespace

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

AssetId TerrainCombinationSource::GrassMaterial() const noexcept {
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
        built = EncodeCombinationAllocations(source.allocations, names, masksHoles, layers);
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
