#include "TerrainMaterialVariant.h"

#include <Core/Move.h>
#include <Material/MaterialStaticVariantRule.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

namespace rocks {

Result<void> DescribeTerrainVariant(const AssetId& source, bool hasLayers,
                                    DerivedAssetDescription& out) noexcept {
    if (auto described = DescribeMaterialDerivedInstance(source, out); !described) {
        return described;
    }

    // layer가 있으면 weightmap 파라미터의 기본값을 instance가 참조한다. 부모가 이미 가졌으면 실제
    // 패키지에는 없을 수 있지만, 레시피만으로는 알 수 없어 있다고 적는다.
    if (!hasLayers) {
        return Result<void>::Success();
    }

    return out.dependencies.TryPushBack(PackageDependencyEntry{
        material::EmptyWeightmapTextureId, PackageDependencyKind::Hard, TypeId{}, false});
}

Result<void> AddTerrainVariantLayer(NamePool& names, StringView layer, uint32 weightmapIndex,
                                    MaterialInstance& instance) noexcept {
    auto name = names.TryIntern(layer);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    material::StaticLayerWeightOverride weight;
    weight.layerName = name.Value();
    weight.weightmapIndex = weightmapIndex;
    return instance.staticLayerWeights.TryPushBack(weight);
}

Result<void> EnableGeneratedSwitch(StringView name, MaterialInstance& instance) noexcept {
    material::StaticSwitchOverride enabled(instance.staticSwitchOverrides.GetAllocator());
    material::MakeGeneratedParameterKey(name, enabled.key);
    enabled.value = true;
    return instance.staticSwitchOverrides.TryPushBack(Move(enabled));
}

} // namespace rocks
