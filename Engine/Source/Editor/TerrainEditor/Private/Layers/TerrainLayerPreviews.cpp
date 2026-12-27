// 칠 layer 썸네일이 그릴 파생 머티리얼(Docs/Design/Terrain 8.10.5절 TND41).
#include "TerrainLayerPreviews.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/DerivedAssetRecipes.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <TerrainMaterial/TerrainLayerPreview.h>

namespace rocks {

Result<SharedPtr<DerivedAssetUse>> TerrainLayerPreviews::Acquire(DerivedAssetRecipes& recipes,
                                                                 const AssetId& material,
                                                                 StringView layer) noexcept {
    using Acquired = Result<SharedPtr<DerivedAssetUse>>;
    for (usize index = uses_.Size(); index > 0; --index) {
        if (!uses_[index - 1].Lock()) {
            (void)uses_.TryRemoveAt(index - 1);
        }
    }

    String value(TerrainAllocator());
    if (auto made = EncodeTerrainLayerPreview(layer, value); !made) {
        return Acquired::Failure(made.Error());
    }

    if (auto reserved = uses_.TryEnsureCapacity(uses_.Size() + 1); !reserved) {
        return Acquired::Failure(reserved.Error());
    }

    auto use = recipes.Acquire({TerrainLayerPreviewGeneratorName, material, value.View()});
    if (!use) {
        return Acquired::Failure(use.Error());
    }

    auto kept = SharedPtr<DerivedAssetUse>::TryMake(TerrainAllocator(), Move(use.Value()));
    if (kept) {
        (void)uses_.TryPushBack(WeakPtr<DerivedAssetUse>(kept.Value())); // 자리를 확보했다
    }

    return kept;
}

void TerrainLayerPreviews::Clear() noexcept {
    for (const WeakPtr<DerivedAssetUse>& use : uses_) {
        if (const SharedPtr<DerivedAssetUse> held = use.Lock()) {
            held->Reset();
        }
    }

    uses_.Clear();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
