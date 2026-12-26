// Polyte 지형의 레벨을 쿠킹해 게임에 올리는 시험이다(Docs/Design/Terrain 16.8절, 16.10절 TN15f2):
// 묶음의 메시가 레벨이나 셀과 함께 올라오고, 바뀐 묶음만 다시 만들며, 낡은 묶음은 쿠킹을 막는다.
// Polyte를 끈 대상과 서버에는 메시가 없다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainPolyteLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <TerrainTools/Polyte/TerrainPolyteMesh.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

namespace rocks::test::terrain_level_polyte_cook_tests_file {

using namespace rocks::test::terrain_polyte_level;

namespace {

// 가로 아홉 component라 묶음은 여덟과 하나다.
constexpr LevelTerrainShape WideShape{9, 1};
constexpr usize WideGroups = 2;
constexpr uint32 ComponentTriangles = 2 * LevelQuads * LevelQuads;
constexpr uint64 CopyId = 0x5720;
constexpr uint64 OuterId = 0x5721;
// 가로 네 component를 둘씩 region 둘로 나눈다(TerrainLevelCellCookTests와 같은 모양이다).
constexpr LevelTerrainShape CellShape{4, 2, 2, 1500, 750.0};
constexpr int64 CellColumns[] = {-1, 0};

bool CookedHasMesh(LevelCookProject& project, StringView profile, AssetId id) noexcept {
    LevelCookedGame game(project.env);
    if (!game.AddCookedFiles(project, profile)) {
        return false;
    }

    for (const CookedManifestEntry& entry : game.manifest.entries) {
        if (entry.asset == id) {
            return true;
        }
    }

    return false;
}

bool IsMeshLoaded(LevelCookedGame& game, AssetId id) noexcept {
    return game.rig.manager->Loader().FindPackage(id).IsOk();
}

// 셀을 내린 뒤 메시가 비워질 때까지 진행을 돌린다.
bool HoldsMeshes(LevelCookedGame& game, const AssetId (&ids)[2],
                 const bool (&expected)[2]) noexcept {
    for (uint32 round = 0; round < LevelLoadRounds; ++round) {
        if (IsMeshLoaded(game, ids[0]) == expected[0] &&
            IsMeshLoaded(game, ids[1]) == expected[1]) {
            return true;
        }

        if (!game.rig.Settle()) {
            return false;
        }
    }

    return false;
}

// 쿠킹한 메시다: component마다 섹션 하나이고 Polyte가 있으며 충돌과 거리장이 없다.
void CheckCookedMesh(LevelCookedGame& game, AssetId id, uint32 components) noexcept {
    AssetRequest request;
    request.id = id;
    auto lease = game.rig.manager->LoadBlocking(request, "TerrainPolyteCook");
    REQUIRE(lease);
    bool isMesh = false;
    REQUIRE(game.rig.manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
        const auto* mesh = Pointer<StaticMesh>(game.rig.manager->Registry(), object);
        if (mesh == nullptr) {
            return;
        }

        isMesh = true;
        CHECK(mesh->materialSlots.Size() == components);
        CHECK(mesh->polyte.IsPresent() && mesh->polyte.sectionCount == components &&
              mesh->polyte.triangleCount == components * ComponentTriangles);
        CHECK(mesh->polyte.texCoordChannels == TerrainPolyteMesh::UvChannelCount);
        CHECK(mesh->renderData.lods.Size() == 1);
        CHECK(mesh->cookedCollision.convexes.IsEmpty() &&
              mesh->cookedCollision.triangles.IsEmpty());
        CHECK(mesh->distanceField.mips.IsEmpty());
        if (mesh->renderData.lods.Size() == 1) {
            const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
            CHECK(lod.sections.Size() == components);
            for (const MeshRenderSection& section : lod.sections) {
                CHECK(!section.enableCollision && !section.affectDistanceFieldLighting);
            }
        }
    }));
    CHECK(isMesh);
}

} // namespace

// 레벨을 올리면 묶음의 메시가 함께 올라온다. heightmap과 충돌도 그대로 있다.
TEST(TerrainTools_LevelCookCarriesPolyteMeshes) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    PolyteLevelProject level(env, "terrain-polyte-cook", WideShape);
    REQUIRE(level.ready && level.project.Cook("Windows", false));
    CHECK(level.generator.builds == WideGroups);
    LevelCookedGame game(env);
    REQUIRE(game.Start(level.project, "Windows", 1));
    for (usize group = 0; group < WideGroups; ++group) {
        const AssetId id = level.MeshIdOf(level.project.terrain, group);
        CHECK(IsMeshLoaded(game, id));
        CheckCookedMesh(game, id, group == 0 ? 8 : 1);
    }

    CHECK(LevelDrawnComponents(game, level.project.terrainGuid) == WideShape.Components());
    LevelCheckGround(level.project, game, true);
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// 다른 Actor만 고친 레벨은 메시를 다시 만들지 않는다. 높이를 고치면 그 묶음만 만든다.
TEST(TerrainTools_LevelCookRebuildsChangedPolyteGroup) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    PolyteLevelProject level(env, "terrain-polyte-recook", WideShape);
    LevelCookProject& project = level.project;
    REQUIRE(level.ready && project.Cook("Windows", false));
    REQUIRE(level.generator.builds == WideGroups);
    const AssetId left = level.MeshIdOf(project.terrain, 0);
    const AssetId right = level.MeshIdOf(project.terrain, 1);

    SpawnParams params;
    params.level = project.level;
    REQUIRE(project.world->SpawnActor<Actor>(params));
    REQUIRE(level.SaveGroups() && project.Cook("Windows", false));
    CHECK(level.generator.builds == WideGroups);

    TerrainComponentEditData* data = level.DataAt(IntVec2(8, 0));
    REQUIRE(data != nullptr);
    data->merged.heights[data->VertexCount() - 1] += LevelHeightStepX;
    REQUIRE(level.SaveGroups() && project.Cook("Windows", false));
    CHECK(level.generator.builds == WideGroups + 1);
    CHECK(level.MeshIdOf(project.terrain, 0) == left);
    const AssetId changed = level.MeshIdOf(project.terrain, 1);
    CHECK(changed != right);
    CHECK(CookedHasMesh(project, "Windows", left) && CookedHasMesh(project, "Windows", changed));
    CHECK(!CookedHasMesh(project, "Windows", right));
}

// 묶음을 갱신하지 않은 채 높이가 바뀐 레벨은 쿠킹하지 않는다.
TEST(TerrainTools_LevelCookRefusesStalePolyteGroup) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    PolyteLevelProject level(env, "terrain-polyte-stale", WideShape);
    REQUIRE(level.ready);
    level.DataAt(IntVec2(3, 0))->merged.heights[0] += LevelHeightStepX;
    REQUIRE(level.project.Save());
    CHECK(!level.project.Cook("Windows", false));
    CHECK(logs.ToolErrors() == 1);
    REQUIRE(level.SaveGroups());
    CHECK(level.project.Cook("Windows", false));
    CHECK(logs.ToolErrors() == 1);
}

// 서버와 Polyte를 끈 대상은 메시를 만들지도 싣지도 않고 경고도 없다.
TEST(TerrainTools_LevelCookOmitsPolyteMeshes) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    PolyteLevelProject level(env, "terrain-polyte-omitted", WideShape);
    LevelCookProject& project = level.project;
    REQUIRE(level.ready && project.Cook("WindowsServer", true));
    project.polyte = false;
    REQUIRE(project.Cook("Android", false));
    CHECK(level.generator.builds == 0);
    for (usize group = 0; group < WideGroups; ++group) {
        const AssetId id = level.MeshIdOf(project.terrain, group);
        CHECK(!CookedHasMesh(project, "WindowsServer", id));
        CHECK(!CookedHasMesh(project, "Android", id));
    }

    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Android", 1));
    CHECK(LevelDrawnComponents(game, project.terrainGuid) == WideShape.Components());
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// region마다 묶음이 따로이고, 메시는 자기 region의 셀이 올라와 있는 동안만 메모리에 있다.
TEST(TerrainTools_LevelCellsHoldTheirPolyteMeshes) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    PolyteLevelProject level(env, "terrain-polyte-cells", CellShape);
    REQUIRE(level.ready && level.project.Cook("Windows", false));
    CHECK(level.generator.builds == 2);
    const TerrainInfo* info = level.project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(
        level.project.terrainGuid);
    REQUIRE(info != nullptr);
    const AssetId ids[2] = {level.MeshIdOf(info->ComponentProxy(IntVec2(0, 0)), 0),
                            level.MeshIdOf(info->ComponentProxy(IntVec2(2, 0)), 0)};
    CHECK(ids[0] != ids[1]);
    LevelCookedGame game(env);
    REQUIRE(game.Start(level.project, "Windows", 1));
    CHECK(HoldsMeshes(game, ids, {false, false}));
    LoadedLevel left;
    LoadedLevel right;
    REQUIRE(game.LoadCell(CellColumns[1], 0, right));
    CHECK(HoldsMeshes(game, ids, {false, true}));
    REQUIRE(game.LoadCell(CellColumns[0], 0, left));
    CHECK(HoldsMeshes(game, ids, {true, true}));
    REQUIRE(game.Unload(right));
    CHECK(HoldsMeshes(game, ids, {true, false}));
    REQUIRE(game.Unload(left));
    CHECK(HoldsMeshes(game, ids, {false, false}));
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// 복제한 레벨은 자기 메시를 자기 데이터에서 만든다.
TEST(TerrainTools_LevelCookDuplicatesPolyteMeshes) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    PolyteLevelProject level(env, "terrain-polyte-copy", WideShape);
    LevelCookProject& project = level.project;
    REQUIRE(level.ready);
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Copy");
    REQUIRE(path);
    REQUIRE(project.set.Duplicate(FixedId(LevelId), path.Value(), FixedId(CopyId), project.lock));
    REQUIRE(project.Cook("Windows", false));
    CHECK(level.generator.builds == 2 * WideGroups);
    for (usize group = 0; group < WideGroups; ++group) {
        auto recipe = level.RecipeOf(project.terrain, group);
        REQUIRE(recipe);
        CHECK(CookedHasMesh(project, "Windows", level.MeshId(recipe.Value())));
        CHECK(CookedHasMesh(project, "Windows", level.MeshId(recipe.Value(), CopyId)));
    }

    CHECK(logs.ToolErrors() == 0);
}

// 지형 레벨을 구워 넣은 스트리밍 레벨은 자기 셀에 안쪽 레벨의 메시를 싣는다. 메시는 하나다.
TEST(TerrainTools_LevelCookEmbedsPolyteMeshes) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    PolyteLevelProject level(env, "terrain-polyte-embed", CellShape);
    LevelCookProject& project = level.project;
    REQUIRE(level.ready);
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Outer");
    REQUIRE(path &&
            NewLevelAsset(env.allocator, project.set, env.types, path.Value(), FixedId(OuterId)));
    auto outer =
        OpenLevel(env.allocator, project.set, *project.world, FixedId(OuterId), nullptr, false);
    REQUIRE(outer);
    REQUIRE(project.world->With<WorldSettings>(
        project.world->LevelWorldSettings(outer.Value().level),
        [](WorldSettings& settings) noexcept {
            settings.streaming.enabled = true;
            settings.streaming.mainGrid.cellSize = CellShape.cellSize;
        }));
    auto instance = project.world->SpawnActor<LevelInstanceActor>(
        SpawnParams::At(Transform{}, outer.Value().level));
    REQUIRE(instance);
    REQUIRE(project.world->With<LevelInstanceActor>(
        instance.Value(), [&](LevelInstanceActor& value) noexcept {
            return value.level.TryAssign(FixedId(LevelId), StringView());
        }));
    REQUIRE(SaveLevel(env.allocator, project.set, project.lock, *project.world, outer.Value().level,
                      FixedId(OuterId)));
    REQUIRE(project.Cook("Windows", false));
    CHECK(level.generator.builds == 2);
    const TerrainInfo* info =
        project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(project.terrainGuid);
    REQUIRE(info != nullptr);
    const AssetId ids[2] = {level.MeshIdOf(info->ComponentProxy(IntVec2(0, 0)), 0),
                            level.MeshIdOf(info->ComponentProxy(IntVec2(2, 0)), 0)};

    LevelCookedGame game(env);
    game.level = OuterId;
    REQUIRE(game.Start(project, "Windows", 1));
    CHECK(HoldsMeshes(game, ids, {false, false}));
    LoadedLevel cell;
    REQUIRE(game.LoadCell(CellColumns[1], 0, cell));
    CHECK(HoldsMeshes(game, ids, {false, true}));
    REQUIRE(game.Unload(cell));
    REQUIRE(game.LoadCell(CellColumns[0], 0, cell));
    CHECK(HoldsMeshes(game, ids, {true, false}));
    REQUIRE(game.Unload(cell));
    CHECK(HoldsMeshes(game, ids, {false, false}));
    CHECK(logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_level_polyte_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
