#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"

#include <AssetRuntime/AssetPackagePreparer.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipes.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/TerrainLayerPreview.h>
#include <TestSupport/Test.h>

// 칠 layer 썸네일의 머티리얼을 주는 가짜 창구다(Docs/Design/Terrain 8.10.5절 TND41). 썸네일이 쓰는
// 것의 수명과 패널의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::layer_preview_support {

// 마지막 레시피와 놓지 않은 수를 적는다.
class PreviewRecipes final : public DerivedAssetRecipes {
public:
    Result<DerivedAssetUse> Acquire(const DerivedAssetRecipeView& recipe) noexcept override {
        CHECK(recipe.generator == TerrainLayerPreviewGeneratorName);
        ++acquires;
        if (error != ErrorCode::None) {
            return Result<DerivedAssetUse>::Failure(error);
        }

        source = recipe.source;
        CHECK(value.TryAssign(recipe.value));
        auto id = DerivedAssetId(recipe);
        if (!id) {
            return Result<DerivedAssetUse>::Failure(id.Error());
        }

        ++live;
        return Result<DerivedAssetUse>::Success(MakeUse(*this, id.Value()));
    }

    uint32 acquires = 0;
    uint32 live = 0;
    ErrorCode error = ErrorCode::None;
    AssetId source{};
    String value{TerrainAllocator()};

private:
    void Release(AssetId id) noexcept override {
        CHECK(!id.IsNull() && live != 0);
        --live;
    }
};

// 그 창구만 있는 준비자다. 패널 시험은 에셋을 읽지 않으므로 나머지는 불리지 않는다.
class PreviewPreparer final : public AssetPackagePreparer {
public:
    explicit PreviewPreparer(PreviewRecipes& recipes) noexcept : recipes_(recipes) {
    }

    Result<AssetPrepareHandle> Begin(AssetId, LoadPriority) noexcept override {
        CHECK(false);
        return Result<AssetPrepareHandle>::Failure(ErrorCode::NotFound);
    }

    AssetPrepareStatus Status(AssetPrepareHandle) const noexcept override {
        CHECK(false);
        return {};
    }

    Result<void> SetPriority(AssetPrepareHandle, LoadPriority) noexcept override {
        CHECK(false);
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    void Release(AssetPrepareHandle) noexcept override {
        CHECK(false);
    }

    Result<void> Pump(AssetEntrySink&, AssetPrepareWork) noexcept override {
        return Result<void>::Success();
    }

    Result<AssetId> FindByPath(StringView) const noexcept override {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId) const noexcept override {
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    Result<void> PrimaryInfo(AssetId, AssetPrimaryInfo&) const noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> ListPrimaryAssets(TypeId, Array<AssetId>&) const noexcept override {
        return Result<void>::Success();
    }

    DerivedAssetRecipes* DerivedRecipes() noexcept override {
        return &recipes_;
    }

private:
    PreviewRecipes& recipes_;
};

// 그 준비자로 도는 에셋 관리자다. 묶은 World보다 오래 산다.
struct PreviewAssets {
    PreviewAssets() noexcept : preparer(recipes), manager(env) {
    }

    bool Start() noexcept {
        constexpr uint64 AnyPackage = 1;
        manager.scene.Add(AnyPackage);
        if (!env.Ready() || !manager.Cook()) {
            return false;
        }

        manager.config.preparer = &preparer;
        return manager.Start();
    }

    asset_test::AssetEnv env;
    PreviewRecipes recipes;
    PreviewPreparer preparer;
    asset_test::ManagerRig manager;
};

} // namespace rocks::test::terrain_editor::layer_preview_support

#endif // ROCKS_WITH_EDITOR_DATA
