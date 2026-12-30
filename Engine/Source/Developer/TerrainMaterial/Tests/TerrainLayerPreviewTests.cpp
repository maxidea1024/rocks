#include "TerrainCombinationSceneTestSupport.h"

#include <AssetDatabase/DerivedAssetDescription.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <TerrainMaterial/TerrainLayerPreview.h>

// 칠 layer 미리보기 생성기의 시험이다(Docs/Design/Terrain 14.5.2절): 레시피 값, 만든 instance의
// layer와 정점 입력.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA

// 이름 하나를 접은 글만 받는다.
TEST(TerrainLayerPreview_DescribesOnlyFoldedNames) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    const TerrainLayerPreview preview;
    const AssetId material = asset_test::FixedId(MaterialIdValue);
    String value(scene.Memory());
    CHECK(EncodeTerrainLayerPreview("", value).Error() == ErrorCode::InvalidArgument);
    CHECK(EncodeTerrainLayerPreview("\xff", value).Error() == ErrorCode::InvalidArgument);
    REQUIRE(EncodeTerrainLayerPreview("GRASS", value));
    CHECK(value.View() == "grass");

    for (const StringView invalid : {StringView(), StringView("Grass"), StringView("\xff")}) {
        DerivedAssetDescription description(scene.Memory());
        const Result<void> described =
            preview.Describe({TerrainLayerPreviewGeneratorName, material, invalid}, description);
        CHECK(!described && described.Error() == ErrorCode::InvalidArgument);
    }

    DerivedAssetDescription description(scene.Memory());
    REQUIRE(
        preview.Describe({TerrainLayerPreviewGeneratorName, material, value.View()}, description));
    CHECK(description.type == GeneratedType<MaterialInstance>::Id());
    // 태그는 부모와 정적 변형 마커다.
    CHECK(description.dependencies.Size() == 3 && description.tags.Size() == 2);
}

// 만든 instance는 원본을 부모로 하고, 그 layer만 weight 1이며, 정적 메시에만 그린다.
TEST(TerrainLayerPreview_BuildsStaticMeshInstance) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    const TerrainLayerPreview preview;
    REQUIRE(scene.generators.Add(preview));
    const DerivedAssetRecipeView recipes[] = {
        {TerrainLayerPreviewGeneratorName, asset_test::FixedId(MaterialIdValue), "grass"}};
    auto id = DerivedAssetId(recipes[0]);
    REQUIRE(id && AddDerivedAsset(scene.project.index, scene.generators, recipes[0]));
    REQUIRE(ResolveDerivedAssets(scene.project.index, scene.generators, recipes));
    auto package = scene.set.Open(id.Value());
    REQUIRE(package);
    ObjectRegistry& registry = scene.set.Registry();
    const ObjectHandle material = editor_set_test::RepresentativeOf(scene.set, MaterialIdValue);
    auto instance = registry.FindChild(scene.set.Access(), package.Value(), "");
    REQUIRE(instance && !material.IsNull());
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, instance.Value(), [&](MaterialInstance& made) noexcept {
            NamePool& names = *registry.Names();
            CHECK(made.parent.Handle() == material);
            CHECK(made.staticLayerWeights.Size() == 1);
            if (made.staticLayerWeights.Size() == 1) {
                CHECK(made.staticLayerWeights[0].layerName == names.TryIntern("grass").Value());
                CHECK(made.staticLayerWeights[0].weightmapIndex == material::FullLayerWeight);
            }

            const auto& traits = made.traitOverrides;
            const Name used = names.TryIntern(material::StaticMeshVertexInputName).Value();
            CHECK(!traits.blendMode.HasValue());
            CHECK(traits.addedVertexInputs.Size() == 1 && traits.addedVertexInputs[0] == used);
            CHECK(!traits.removedVertexInputs.Contains(used));
            CHECK(traits.removedVertexInputs.Contains(
                names.TryIntern(material::TerrainVertexInputName).Value()));
            return true;
        }));
    CHECK(CheckEntryMatchesPackage(scene, id.Value(), package.Value(), instance.Value()));
}

#endif

} // namespace rocks::material_cook_test
