#pragma once

#include "../../MaterialCook/Tests/MaterialLayerWeightSceneTestSupport.h"

#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Base/Compiler.h>
#include <Core/Optional.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 노드를 등록하고 원본 머티리얼을 패키지 집합에서 여는 시험 장면이다(Docs/Design/Terrain
// 14.5.1절). 조합 생성기와 칠 layer 이름의 시험이 함께 쓴다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
inline constexpr usize CombinationPackageCount = 3;
inline constexpr uint64 CombinationParentId = VariantScene::FirstIdValue;
inline constexpr StringView CombinationFiles[CombinationPackageCount] = {
    "Terrain.rasset", "Brick.rasset", "EmptyWeightmap.rasset"};

// 원본 머티리얼, 텍스처, 빈 weightmap(선택)이 디스크에 있고 생성기를 건 패키지 집합이다.
struct CombinationScene {
    explicit CombinationScene(bool hasEmptyWeightmap = true) noexcept
        : source(TerrainMaterialNodes(), hasEmptyWeightmap), project(Memory()),
          generators(Memory()), set(Memory(), editor_set_test::Config(Env(), project)) {
        ready = source.ready && project.ready && project.files.Ready() && generators.Add(generator);
        for (usize slot = 0; ready && slot < (hasEmptyWeightmap ? CombinationPackageCount
                                                                : CombinationPackageCount - 1);
             ++slot) {
            const Array<uint8> bytes = asset_test::Write(
                Memory(), source.Registry(), source.variants.scene.packages[slot].Handle(),
                asset_test::EditorOptions());
            ready = !bytes.IsEmpty() && project.files.AddFile(CombinationFiles[slot], bytes.View());
        }

        // 원본을 부모로 하는 보통 instance다(그것도 원본이 될 수 있다).
        ready = ready && source.variants.Setup(0, source.variants.scene.material, -1, NoEdit);
        if (ready) {
            const Array<uint8> bytes =
                asset_test::Write(Memory(), source.Registry(), source.variants.packages[0].Handle(),
                                  asset_test::EditorOptions());
            ready = !bytes.IsEmpty() && project.files.AddFile("Parent.rasset", bytes.View());
        }

        ready = ready && project.Rebuild() && set.Initialize();
        (void)set.SetDerivedGenerators(&generators);
    }

    asset_test::AssetEnv& Env() noexcept {
        return source.variants.scene.env;
    }

    Allocator& Memory() noexcept {
        return Env().allocator;
    }

    // 원본 sourceId와 값 value의 조합 하나를 색인에 두고 그 id를 돌려준다. 실패하면 null이다.
    AssetId Resolve(uint64 sourceId, StringView value) noexcept {
        const DerivedAssetRecipeView recipes[] = {
            {TerrainMaterialGeneratorName, asset_test::FixedId(sourceId), value}};
        auto id = DerivedAssetId(recipes[0]);
        return id && AddDerivedAsset(project.index, generators, recipes[0]) &&
                       ResolveDerivedAssets(project.index, generators, recipes)
                   ? id.Value()
                   : AssetId{};
    }

    // 원본 sourceId와 값 value의 조합을 열어 blend mode 덮어쓰기를 돌려준다. 열지 못하면 시험이
    // 실패하고 없음을 돌려준다.
    Optional<BlendMode> OpenBlendMode(uint64 sourceId, StringView value) noexcept {
        const AssetId id = Resolve(sourceId, value);
        auto package = set.Open(id);
        CHECK(!id.IsNull() && package);
        if (!package) {
            return {};
        }

        auto instance = set.Registry().FindChild(set.Access(), package.Value(), "");
        CHECK(instance);
        Optional<BlendMode> result;
        if (instance) {
            CHECK(asset_test::WithBorrow<MaterialInstance>(
                set.Registry(), instance.Value(), [&](MaterialInstance& made) noexcept {
                    result = made.traitOverrides.blendMode;
                    return true;
                }));
        }

        return result;
    }

    WeightedMaterialScene source;
    editor_set_test::Project project;
    TerrainMaterialCombination generator;
    DerivedAssetGeneratorTable generators;
    EditorPackageSet set;
    bool ready = false;
};
#endif

} // namespace rocks::material_cook_test
