#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../MaterialCook/Tests/MaterialVariantSceneTestSupport.h"

#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <PlumeCook/PlumeStaticSwitchMaterial.h>

// PlumeStaticSwitchMaterial 생성기 시험이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5·10.19.6절): Describe의 타입·의존·태그와 정규형이 아닌
// 값·모르는 정점 입력 거부, Build의 이름이 같은 static switch 덮기(대소문자 무시), 없는 이름 무시,
// 정점 입력 하나.
namespace rocks::material_cook_test {

namespace {

constexpr usize StaticSwitchSourceCount = 2;
constexpr StringView StaticSwitchFiles[StaticSwitchSourceCount] = {"Material.rasset",
                                                                   "Brick.rasset"};

// 원본 머티리얼(static switch UseConstant — 기본 거짓)과 텍스처가 디스크에 있고 생성기를 건 패키지
// 집합이다.
struct StaticSwitchScene {
    StaticSwitchScene() noexcept
        : project(Memory()), generators(Memory()),
          set(Memory(), editor_set_test::Config(variants.scene.env, project)) {
        ready =
            variants.ready && project.ready && project.files.Ready() && generators.Add(generator);
        for (usize slot = 0; ready && slot < StaticSwitchSourceCount; ++slot) {
            const Array<uint8> bytes = asset_test::Write(Memory(), *variants.scene.env.source,
                                                         variants.scene.packages[slot].Handle(),
                                                         asset_test::EditorOptions());
            ready =
                !bytes.IsEmpty() && project.files.AddFile(StaticSwitchFiles[slot], bytes.View());
        }

        ready = ready && project.Rebuild() && set.Initialize();
        (void)set.SetDerivedGenerators(&generators);
    }

    Allocator& Memory() noexcept {
        return variants.scene.env.allocator;
    }

    VariantScene variants;
    editor_set_test::Project project;
    PlumeStaticSwitchMaterial generator;
    DerivedAssetGeneratorTable generators;
    EditorPackageSet set;
    bool ready = false;
};

} // namespace

TEST(PlumeStaticSwitch_GeneratorDescribe) {
    SystemAllocator allocator;
    const PlumeStaticSwitchMaterial generator;
    const AssetId material = asset_test::FixedId(MaterialIdValue);
    // 사용 대상은 PlumeSprite·PlumeRibbon·PlumeMesh다(PU7e5a·PU7e5b). 그 밖 이름은 거부한다.
    for (const StringView invalid :
         {StringView(), StringView("PlumeSprite"), StringView("PlumeSprite|B=1;A=1"),
          StringView("PlumeBeam|A=1"), StringView("Unknown|A=1"),
          StringView("PlumeSprite|A=1;a=1")}) {
        DerivedAssetDescription description(allocator);
        const Result<void> described =
            generator.Describe({PlumeStaticSwitchGeneratorName, material, invalid}, description);
        CHECK(!described && described.Error() == ErrorCode::InvalidArgument);
    }

    for (const StringView valid : {StringView("PlumeRibbon|A=1"), StringView("PlumeMesh|A=1")}) {
        DerivedAssetDescription other(allocator);
        CHECK(generator.Describe({PlumeStaticSwitchGeneratorName, material, valid}, other));
    }

    DerivedAssetDescription description(allocator);
    REQUIRE(generator.Describe(
        {PlumeStaticSwitchGeneratorName, material, "PlumeSprite|UseConstant=1"}, description));
    CHECK(description.type == GeneratedType<MaterialInstance>::Id());
    // 원본 Hard·Build 의존과 부모·static 변형 태그다.
    CHECK(description.dependencies.Size() == 2 && description.tags.Size() == 2);
    CHECK(generator.Version() == 1);
}

// 만든 instance는 원본을 부모로 하고, 이름이 같은 static switch(대소문자 무시)를 덮으며 없는 이름은
// 무시하고, Plume Sprite 정점 입력만 컴파일한다.
TEST(PlumeStaticSwitch_GeneratorBuild) {
    StaticSwitchScene scene;
    REQUIRE(scene.ready);
    const DerivedAssetRecipeView recipes[] = {{PlumeStaticSwitchGeneratorName,
                                               asset_test::FixedId(MaterialIdValue),
                                               "PlumeSprite|Missing=0;useconstant=1"}};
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
            CHECK(made.staticSwitchOverrides.Size() == 1);
            if (made.staticSwitchOverrides.Size() == 1) {
                CHECK(made.staticSwitchOverrides[0].key.parameterId == VariantScene::StaticFlagId);
                CHECK(made.staticSwitchOverrides[0].value);
            }

            const auto& traits = made.traitOverrides;
            const Name used = names.TryIntern(material::PlumeSpriteVertexInputName).Value();
            CHECK(traits.addedVertexInputs.Size() == 1 && traits.addedVertexInputs[0] == used);
            CHECK(!traits.removedVertexInputs.Contains(used));
            CHECK(traits.removedVertexInputs.Contains(
                names.TryIntern(material::StaticMeshVertexInputName).Value()));
            return true;
        }));
}

} // namespace rocks::material_cook_test

#endif
