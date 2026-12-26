#pragma once

#include <AssetRuntime/DerivedAssetRecipeView.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// 소유하는 파생 에셋 레시피다(Docs/Design/AssetSystem 24.1절). 쓰는 법은 DerivedAsset.h에 있다.
struct DerivedAssetRecipe {
    explicit DerivedAssetRecipe(Allocator& allocator) noexcept
        : generator(allocator), value(allocator) {
    }

    DerivedAssetRecipeView View() const noexcept {
        return DerivedAssetRecipeView{generator.View(), source, value.View()};
    }

    // from의 사본이 된다. 오류: 할당 실패(그때 일부만 바뀌었을 수 있다).
    ROCKS_ASSETRUNTIME_API Result<void> TryAssign(const DerivedAssetRecipeView& from) noexcept;

    String generator;
    AssetId source{};
    String value;
};

} // namespace rocks
