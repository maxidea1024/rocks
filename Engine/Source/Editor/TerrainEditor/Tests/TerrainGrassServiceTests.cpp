// 저장한 에셋에서 읽는 grass 머티리얼과, 편집 World 서비스에 붙은 grass map 만들기의 시험이다
// (Docs/Design/Terrain 6.8.7절 4 — 에디터 데이터 빌드): 저장하지 않은 편집, 함수를 고친 뒤의 해시,
// 머티리얼이 아닌 에셋, 자동 저장과 레벨 저장, 다시 연 레벨.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <TerrainEditor/Grass/TerrainEditorGrassMaterials.h>
#include <TerrainMaterial/TerrainMaterialModule.h>

#include "../../../Developer/TerrainTools/Tests/TerrainGrassAssetsTestSupport.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainGrassBuildTestSupport.h"

namespace rocks::test::terrain_editor::grass_service_tests_file {

using namespace service_support;
using grass_build_support::CurrentKey;
using grass_build_support::FakeGrassRenderer;
using grass_build_support::ReadGrass;
using terrain_grass_assets::GrassAssets;
using terrain_grass_assets::GrassFunctionId;
using terrain_grass_assets::GrassMaterialId;
using terrain_grass_assets::GrassOutputName;
using terrain_grass_assets::GrassTypeId;

namespace {

constexpr uint64 GrassMissingId = 5601;

bool RegisterGrassTypes(ModuleRegistration& modules) noexcept {
    return ServiceRegisterTerrainTypes(modules) && RegisterTerrainMaterialTypes(modules).IsOk();
}

// 레벨과 grass를 내는 머티리얼을 가진 장면이다. 에셋을 고치도록 쓰기 구간을 쥐고 있다.
struct GrassServiceScene {
    explicit GrassServiceScene(AssetEnv& env) noexcept : setup(env) {
        setup.level.extraTypes = &RegisterGrassTypes;
        if (!setup.Start(env, false) || !setup.Register() || !setup.OpenLevel()) {
            return;
        }

        auto begun = setup.level.base.session.BeginWrite();
        if (!begun) {
            return;
        }

        auto made = UniquePtr<editor::AssetWriteScope>::TryMake(allocator, Move(begun.Value()));
        if (!made) {
            return;
        }

        scope = Move(made.Value());
        auto created = UniquePtr<GrassAssets>::TryMake(
            allocator, env, setup.Packages(), scope->Lock(), setup.level.base.hooks, tokens);
        if (created) {
            assets = Move(created.Value());
            ready = assets->ready;
        }
    }

    SystemAllocator allocator;
    ServiceTerrainScene setup;
    Array<AssetTypeHookRegistration> tokens{allocator};
    UniquePtr<editor::AssetWriteScope> scope;
    UniquePtr<GrassAssets> assets;
    bool ready = false;
};

} // namespace

// 저장한 내용만 답한다. 머티리얼이 부르는 함수에 저장하지 않은 편집이 있어도 기다리고, 저장하면 새
// 해시를 준다.
TEST(TerrainEditor_GrassMaterialsReadSavedAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.setup.Packages();
    TerrainEditorGrassMaterials materials(scene.setup.services);
    const uint64 first = materials.Refresh();
    auto found = materials.Find(FixedId(GrassMaterialId));
    REQUIRE(found && found.Value() != nullptr);
    const ContentHash hash = found.Value()->hash;
    REQUIRE(found.Value()->outputs.Size() == 1);
    CHECK(found.Value()->outputs[0].name.View() == GrassOutputName);
    CHECK(found.Value()->outputs[0].grassType == FixedId(GrassTypeId));
    CHECK(materials.Refresh() == first);

    // 머티리얼이 아니거나 없는 에셋은 grass가 없는 것이지 오류가 아니다.
    const AssetId others[] = {FixedId(GrassTypeId), FixedId(GrassMissingId), AssetId{}};
    for (const AssetId& other : others) {
        auto none = materials.Find(other);
        CHECK((none && none.Value() == nullptr));
    }

    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        set.Registry(), editor_set_test::RepresentativeOf(set, GrassFunctionId),
        [&](MaterialFunction& function) noexcept {
            return scene.assets->AddNode(function.graph, TerrainLayerWeightNodeType,
                                         TerrainLayerWeightProperties{});
        }));
    REQUIRE(set.MarkDirty(FixedId(GrassFunctionId)));
    const uint64 edited = materials.Refresh();
    CHECK(edited > first);
    CHECK(materials.Find(FixedId(GrassMaterialId)).Error() == ErrorCode::NotReady);
    CHECK(materials.Refresh() == edited);
    REQUIRE(scene.assets->Save(GrassFunctionId));
    CHECK(materials.Refresh() > edited);
    auto saved = materials.Find(FixedId(GrassMaterialId));
    REQUIRE(saved && saved.Value() != nullptr);
    CHECK(!(saved.Value()->hash == hash));
    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

// 서비스 tick이 map을 만들고 레벨은 저장된 채로 둔다. 자동 저장은 만들지 않고, 레벨 저장은 남은
// 것을 끝낸다. 다시 연 레벨은 그릴 것이 없다.
TEST(TerrainEditor_GrassServiceBuildsAndSaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassServiceScene scene(env);
    REQUIRE(scene.ready);
    ServiceTerrainScene& setup = scene.setup;
    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    REQUIRE(setup.level.SaveSettled());
    setup.service.SetGrassRenderer(&renderer);
    setup.services.Tick();
    REQUIRE(renderer.waiting.Size() == 1);
    CHECK(renderer.waiting[0].material == FixedId(GrassMaterialId));
    const usize undo = setup.History().UndoCount();
    renderer.CompleteAll();
    setup.services.Tick();
    CHECK(ReadGrass(setup.GetWorld(), setup.spawned.component).map);
    CHECK(!setup.LevelDirty() && setup.History().UndoCount() == undo);

    REQUIRE(scene.assets->Touch<Material>(GrassMaterialId));
    setup.services.NotifySaving(FixedId(MainLevelId), true);
    CHECK(renderer.waits == 0);
    REQUIRE(setup.level.SaveSettled());
    CHECK(renderer.waits == 1 && !setup.LevelDirty());
    TerrainEditorGrassMaterials materials(setup.services);
    auto grass = materials.Find(FixedId(GrassMaterialId));
    REQUIRE(grass && grass.Value() != nullptr);
    const ContentHash key = ReadGrass(setup.GetWorld(), setup.spawned.component).key;
    CHECK(key == CurrentKey(setup.GetWorld(), setup.spawned.component, grass.Value()->hash));

    const uint32 begins = renderer.begins;
    REQUIRE(setup.level.levels->Close());
    REQUIRE(setup.OpenLevel());
    setup.services.Tick();
    setup.services.Tick();
    const TerrainInfo* info = setup.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    const TerrainGrassBuilder* builder = setup.service.FindGrassBuilder(setup.GetWorld());
    REQUIRE(builder != nullptr);
    CHECK(builder->PendingCount() == 0 && renderer.begins == begins);
    CHECK(ReadGrass(setup.GetWorld(), info->FindComponent(IntVec2{})).key == key);
    setup.service.SetGrassRenderer(nullptr);
    CHECK(setup.EditorErrors() == 0 && setup.EditorWarnings() == 0);
}

} // namespace rocks::test::terrain_editor::grass_service_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
