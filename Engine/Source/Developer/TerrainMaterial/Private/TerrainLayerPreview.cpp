// 칠 layer 하나의 미리보기 머티리얼(Docs/Design/Terrain 14.5.2절).
#include "TerrainMaterialVariant.h"

#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <TerrainMaterial/TerrainLayerPreview.h>

namespace rocks {

namespace {

// 값이 EncodeTerrainLayerPreview의 글인지 본다. 다른 글을 받으면 같은 그림에 id가 여럿 생긴다.
Result<void> CheckLayerPreviewValue(Allocator& allocator, StringView value) noexcept {
    String canonical(allocator);
    if (auto made = EncodeTerrainLayerPreview(value, canonical); !made) {
        return made;
    }

    return canonical.View() == value ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> EncodeTerrainLayerPreview(StringView layer, String& out) noexcept {
    if (layer.IsEmpty() || !layer.IsValidUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return material::FoldLayerName(layer, out);
}

Result<void> TerrainLayerPreview::Describe(const DerivedAssetRecipeView& recipe,
                                           DerivedAssetDescription& out) const noexcept {
    if (auto checked = CheckLayerPreviewValue(out.tags.GetAllocator(), recipe.value); !checked) {
        return checked;
    }

    return DescribeTerrainVariant(recipe.source, true, out);
}

Result<void> TerrainLayerPreview::Build(const DerivedAssetBuildContext& context) const noexcept {
    if (auto checked = CheckLayerPreviewValue(context.allocator, context.recipe.value); !checked) {
        return checked;
    }

    if (auto linked = LinkMaterialDerivedInstance(context); !linked) {
        return linked;
    }

    auto filled = FillMaterialDerivedInstance(
        context, [&](NamePool& names, MaterialInstance& instance) noexcept {
            auto added = AddTerrainVariantLayer(names, context.recipe.value,
                                                material::FullLayerWeight, instance);
            if (!added) {
                return added;
            }

            return UseOnlyVertexInput(names, material::StaticMeshVertexInputName,
                                      instance.traitOverrides);
        });
    if (!filled) {
        return filled;
    }

    return SyncMaterialDerivedInstance(context);
}

} // namespace rocks
