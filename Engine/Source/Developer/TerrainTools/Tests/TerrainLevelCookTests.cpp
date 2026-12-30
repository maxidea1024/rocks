// 지형이 있는 레벨을 저장하고 쿠킹해 게임 World에 올리는 시험이다(Docs/Design/Terrain 9.7.5절
// TN12a4): 화면이 있는 profile은 지형 component와 충돌 행을 모두 내고, 전용 서버 profile은 충돌만
// 낸다. stripPhysicsWhenCookedServer는 너겟이 있는 상태에서 껐다 켜도 결과가 따라 바뀐다. grass를
// 내는 머티리얼의 지형은 grass 종류와 메시까지 함께 쿠킹하고 낡은 grass map을 거부한다(6.8.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainGrassAssetsTestSupport.h"
#include "TerrainLevelCookTestSupport.h"

#include <Base/InitializerList.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_level_cook_tests_file {

using namespace rocks::test::terrain_level_cook;

namespace {

// 모든 component에 지금 값으로 만든 grass map을 저장하고 레벨을 저장한다.
bool StoreLevelGrass(LevelCookProject& project, terrain_grass_assets::GrassAssets& grass) noexcept {
    const TerrainInfo* info =
        project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(project.terrainGuid);
    Array<ObjectHandle> components(project.env.allocator);
    if (info == nullptr || !info->ComponentsInRowMajorOrder(components)) {
        return false;
    }

    for (const ObjectHandle component : components) {
        if (!grass.StoreMeadow(*project.world, component, LevelQuads)) {
            return false;
        }
    }

    return project.Save();
}

// profile의 쿠킹 결과에 에셋 id가 있는지다.
bool CookedHas(LevelCookProject& project, StringView profile, uint64 id) noexcept {
    LevelCookedGame game(project.env);
    if (!game.AddCookedFiles(project, profile)) {
        return false;
    }

    for (const CookedManifestEntry& entry : game.manifest.entries) {
        if (entry.asset == FixedId(id)) {
            return true;
        }
    }

    return false;
}

} // namespace

// 화면이 있는 profile은 렌더 값과 충돌을 모두 올린다.
TEST(TerrainTools_LevelCookLoadsInAGame) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-level-cook");
    REQUIRE(project.ready);
    REQUIRE(project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Windows", 1));
    CHECK(LevelDrawnComponents(game, project.terrainGuid) == project.shape.Components());
    LevelCheckGround(project, game, true);
    CHECK(!game.Subsystem().HasMergeRequests(project.terrainGuid));
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// 전용 서버 profile은 화면 값 없이 충돌 질의에 답한다. 빼기 필드를 켜면 충돌도 빠지고, 다시 끄면
// 돌아온다(행의 편집 byte는 그대로라 너겟 키가 필드를 따라야 한다). 화면이 있는 profile은 필드를
// 보지 않는다.
TEST(TerrainTools_LevelCookStripsServerCollision) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-level-strip");
    REQUIRE(project.ready);
    uint64 salt = 1;
    for (const bool strip : {false, true, false}) {
        REQUIRE(project.StripOnServer(strip));
        REQUIRE(project.Cook("WindowsServer", true));
        LevelCookedGame server(env);
        REQUIRE(server.Start(project, "WindowsServer", salt++));
        CHECK(LevelDrawnComponents(server, project.terrainGuid) == 0u);
        LevelCheckGround(project, server, !strip);
    }

    REQUIRE(project.StripOnServer(true));
    REQUIRE(project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Windows", salt));
    LevelCheckGround(project, game, true);
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// grass 종류와 메시는 레벨에서 따라간 대상이다. 전용 서버는 메시를 빼고 grass map을 보지 않는다.
// 레벨을 건드리지 않고 머티리얼이 부르는 함수만 고쳐도, 너겟이 있는 쿠킹이 낡은 map을 알아본다.
TEST(TerrainTools_LevelCookFollowsGrass) {
    using namespace terrain_grass_assets;
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env) && RegisterTerrainMaterialTypes(env.modules));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-level-grass");
    REQUIRE(project.ready);
    GrassAssets grass(env, project.set, project.lock, project.hooks, project.tokens);
    REQUIRE(grass.ready && grass.UseMaterial(*project.world, project.terrain, GrassMaterialId));
    REQUIRE(StoreLevelGrass(project, grass));
    REQUIRE(project.Cook("Windows", false));
    CHECK(CookedHas(project, "Windows", GrassTypeId));
    CHECK(CookedHas(project, "Windows", GrassMeshId));
    REQUIRE(project.Cook("WindowsServer", true));
    CHECK(!CookedHas(project, "WindowsServer", GrassMeshId));
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);

    REQUIRE(grass.Touch<MaterialFunction>(GrassFunctionId));
    CHECK(!project.Cook("Windows", false));
    CHECK(logs.ToolErrors() == 1);
    CHECK(project.Cook("WindowsServer", true));
    REQUIRE(StoreLevelGrass(project, grass));
    CHECK(project.Cook("Windows", false));
    CHECK(logs.ToolErrors() == 1);
}

} // namespace rocks::test::terrain_level_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
