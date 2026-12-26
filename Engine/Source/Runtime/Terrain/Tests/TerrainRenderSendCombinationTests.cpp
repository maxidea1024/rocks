// 저장하지 않은 조합을 에셋 관리자의 창구로 쥐는 시험이다(Docs/Design/Terrain 14.7.2절, 에셋 시스템
// 24.7절): 그리는 동안 쥐고, 얻지 못하면 Error 한 번 뒤 엔진 기본 머티리얼로 그린다.
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <EngineAssets/ComponentAssetLoader.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_render_send_combination_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr AssetId RecipeMaterial{Guid{0x7265636970656d61ull, 1}};
constexpr uint64 RecipePackage = 1;
constexpr IntVec2 RecipeBases[] = {IntVec2{0, 0}, IntVec2{SendQuads, 0}};

// 조합 창구만 있는 준비자다. 지형 송신은 에셋을 요청하지 않으므로 나머지는 불리지 않는다.
class RecipePreparer final : public AssetPackagePreparer {
public:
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
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    DerivedAssetRecipes* DerivedRecipes() noexcept override {
        return &recipes;
    }

    SendFakeRecipes recipes;
};

// 에셋 관리자를 묶은 ComponentAssetLoader가 있는 World다. World가 관리자보다 먼저 사라진다.
struct RecipeRig {
    RecipeRig() noexcept
        : manager(env), loaderType(ComponentAssetLoader::Type()), rig(&loaderType),
          components(TerrainAllocator()) {
    }

    bool Ready() noexcept {
        manager.scene.Add(RecipePackage);
        if (!env.Ready() || !manager.Cook()) {
            return false;
        }

        manager.config.preparer = &preparer;
        if (!manager.Start() || !rig.Ready()) {
            return false;
        }

        auto* loader = rig.GetWorld().GetSubsystem<ComponentAssetLoader>();
        if (loader == nullptr || !loader->BindManager(*manager.manager)) {
            return false;
        }

        rig.scene.Connect();
        SendTerrain desc;
        desc.material = RecipeMaterial;
        terrain = rig.Spawn(desc, RecipeBases, components);
        return SendAssignPair(rig.GetWorld(), terrain, components.View(), SendHeightmap(2)).IsOk();
    }

    Result<void> Resend() noexcept {
        return rig.GetWorld().With<TerrainProxy>(
            terrain, [](TerrainProxy& proxy) noexcept { return proxy.ResendRenderValues(); });
    }

    asset_test::AssetEnv env;
    RecipePreparer preparer;
    asset_test::ManagerRig manager;
    WorldSubsystemType loaderType;
    SendRig rig;
    Array<ObjectHandle> components;
    ObjectHandle terrain{};
};

} // namespace

// component마다 그리는 동안 조합의 사용을 하나씩 쥐고, 그리지 않으면 놓는다.
TEST(Terrain_RenderSendHoldsUnsavedCombinations) {
    RecipeRig recipe;
    REQUIRE(recipe.Ready());
    SendFakeRecipes& recipes = recipe.preparer.recipes;
    REQUIRE(recipe.rig.Tick());
    CHECK(recipe.rig.scene.componentCount == 2 && recipes.held == 2);
    CHECK(recipe.rig.materials.LiveCount() == 2);

    // 값만 다시 보내면 조합을 다시 얻지 않는다.
    const uint32 acquires = recipes.acquires;
    REQUIRE(recipe.Resend());
    CHECK(recipes.acquires == acquires && recipes.held == 2);

    REQUIRE(recipe.rig.GetWorld().DestroyComponent(recipe.components[0]));
    REQUIRE(recipe.rig.Tick());
    CHECK(recipes.held == 1);
    REQUIRE(recipe.rig.GetWorld().Shutdown());
    CHECK(recipes.held == 0 && recipe.rig.materials.LiveCount() == 0);
}

// 조합을 만들지 못하면 그 자리만 엔진 기본 머티리얼이다. 같은 실패는 한 번만 알리고, 다음 송신이
// 다시 해 본다. 할당 실패는 송신 실패다.
TEST(Terrain_RenderSendMissingCombinationUsesTheDefault) {
    RecipeRig recipe;
    recipe.preparer.recipes.failure = ErrorCode::InvalidArgument;
    REQUIRE(recipe.Ready());
    SendRig& rig = recipe.rig;
    REQUIRE(rig.Tick());
    CHECK(rig.scene.componentCount == 2 && rig.logs.Errors() == 2);
    for (const IntVec2 base : RecipeBases) {
        const SendFakeScene::Item* item = rig.scene.Find(base);
        REQUIRE(item != nullptr);
        CHECK(item->materialCount == 1 && item->materials[0].IsNull());
    }

    REQUIRE(recipe.Resend());
    REQUIRE(recipe.Resend());
    CHECK(rig.logs.Errors() == 2 && rig.materials.createdCount == 0);
    CHECK(recipe.preparer.recipes.acquires == 6);

    recipe.preparer.recipes.failure = ErrorCode::None;
    REQUIRE(recipe.Resend());
    CHECK(rig.logs.Errors() == 2 && rig.materials.LiveCount() == 2);
    CHECK(rig.scene.Find(RecipeBases[0])->materials[0].IsRuntime());
    CHECK(rig.scene.Count(SendCall::RemoveComponent) == 0);

    // 원본이 바뀌어 새 조합이 필요할 때 메모리가 모자라면 그리지 않고 Error다.
    recipe.preparer.recipes.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.On(recipe.components[0], [](TerrainComponent& value) noexcept {
        value.overrideMaterial.asset = AssetId{Guid{RecipeMaterial.value.high, 2}};
        value.ResendRenderValues();
    }));
    CHECK(rig.logs.Errors() == 3 && !rig.IsSent(recipe.components[0]));
    CHECK(recipe.preparer.recipes.held == 1 && rig.materials.LiveCount() == 1);
    REQUIRE(rig.GetWorld().Shutdown());
    CHECK(recipe.preparer.recipes.held == 0);
}

} // namespace rocks::test::terrain_render_send_combination_tests_file
