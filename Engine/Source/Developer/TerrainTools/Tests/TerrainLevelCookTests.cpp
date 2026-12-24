// 지형이 있는 레벨을 저장하고 쿠킹해 게임 World에 올리는 시험이다(Docs/Design/Terrain 9.7.5절
// TN12a4): 화면이 있는 profile은 지형 component와 충돌 행을 모두 내고, 전용 서버 profile은 충돌만
// 낸다. stripPhysicsWhenCookedServer는 너겟이 있는 상태에서 껐다 켜도 결과가 따라 바뀐다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainLevelCookTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_level_cook_tests_file {

using namespace rocks::test::terrain_level_cook;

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

} // namespace rocks::test::terrain_level_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
