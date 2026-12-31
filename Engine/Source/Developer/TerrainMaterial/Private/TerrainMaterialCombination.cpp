#include "TerrainDecodedCombination.h"
#include "TerrainMaterialLog.h"
#include "TerrainMaterialVariant.h"

#include <Core/Diagnostics/Log.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>

namespace rocks {

namespace {

// 부모가 정한 blend mode가 Opaque면 Masked로 덮는다(UE GetCombinationMaterial,
// L/Private/LandscapeEdit.cpp:603–627). 엔진 기본 머티리얼은 구멍 mask가 없어 덮어도 뚫리지
// 않으므로 그대로 둔다.
Result<void> MaskOpaqueParent(const DerivedAssetBuildContext& context,
                              material::MaterialTraitOverrides& traits) noexcept {
    auto masking = ResolveTerrainHoleMasking(context.packages.Registry(), context.packages.Access(),
                                             context.source);
    if (!masking) {
        return Result<void>::Failure(masking.Error());
    }

    if (masking.Value() == TerrainHoleMasking::Impossible) {
        Log::Warning(LogTerrainMaterial,
                     "Terrain material {Source} has no hole material and is based on the engine "
                     "default material; painted holes stay visible",
                     context.recipe.source);
    } else if (masking.Value() == TerrainHoleMasking::OverrideToMasked) {
        traits.blendMode = BlendMode::Masked;
    }

    return Result<void>::Success();
}

Result<void> FillCombination(const DerivedAssetBuildContext& context,
                             const TerrainDecodedCombination& layers, NamePool& names,
                             MaterialInstance& instance) noexcept {
    const bool isPolyte = layers.kind == TerrainCombinationKind::Polyte;
    if (layers.kind == TerrainCombinationKind::HeightmapHoles) {
        if (auto masked = MaskOpaqueParent(context, instance.traitOverrides); !masked) {
            return masked;
        }
    }

    for (usize index = 0; index < layers.names.Size(); ++index) {
        if (auto added = AddTerrainVariantLayer(names, layers.names[index].View(),
                                                layers.weightmapIndices[index], instance);
            !added) {
            return added;
        }
    }

    // 메시의 weightmap 좌표는 component 안의 정규 좌표라 배치를 파라미터로 준다(16.4·16.5절).
    if (isPolyte) {
        if (auto enabled =
                EnableGeneratedSwitch(material::WeightmapUvScaleBiasParameterName, instance);
            !enabled) {
            return enabled;
        }
    }

    return UseOnlyVertexInput(
        names, isPolyte ? material::PolyteVertexInputName : material::TerrainVertexInputName,
        instance.traitOverrides);
}

} // namespace

Result<void> TerrainMaterialCombination::Describe(const DerivedAssetRecipeView& recipe,
                                                  DerivedAssetDescription& out) const noexcept {
    Allocator& allocator = out.tags.GetAllocator();
    TerrainDecodedCombination layers(allocator);
    if (auto read = layers.Read(allocator, recipe.value); !read) {
        return read;
    }

    return DescribeTerrainVariant(recipe.source, !layers.names.IsEmpty(), out);
}

Result<void>
TerrainMaterialCombination::Build(const DerivedAssetBuildContext& context) const noexcept {
    if (auto linked = LinkMaterialDerivedInstance(context); !linked) {
        return linked;
    }

    TerrainDecodedCombination layers(context.allocator);
    if (auto read = layers.Read(context.allocator, context.recipe.value); !read) {
        return read;
    }

    auto filled = FillMaterialDerivedInstance(
        context, [&](NamePool& names, MaterialInstance& instance) noexcept {
            return FillCombination(context, layers, names, instance);
        });
    if (!filled) {
        return filled;
    }

    return SyncMaterialDerivedInstance(context);
}

} // namespace rocks
