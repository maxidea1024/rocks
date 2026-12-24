// terrain-grass 명령의 시험이다(Docs/Design/Terrain 6.8.2절 "명령 terrain-grass", 6.8.7절 4 —
// 에디터 데이터 빌드): 인자, 만들고 저장, 할 일 없음, 모두 다시 만들기, 그릴 수 없음, 실패 목록.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Commandlets/TerrainGrassCommand.h"
#include "../Private/Commandlets/TerrainGrassOptions.h"
#include "TerrainCommandTestSupport.h"
#include "TerrainGrassServiceTestSupport.h"

namespace rocks::test::terrain_editor::grass_command_tests_file {

using namespace command_support;
using grass_service_support::FakeGrassRenderer;
using grass_service_support::GrassAssets;
using grass_service_support::GrassMaterialId;
using grass_service_support::ReadGrass;

namespace {

// grass 머티리얼을 쓰는 지형의 레벨을 저장하고 닫은 프로젝트다.
struct GrassCommandScene : CommandScene {
    explicit GrassCommandScene(AssetEnv& env) noexcept : CommandScene(env), tokens(env.allocator) {
        level.extraTypes = &grass_service_support::RegisterGrassTypes;
        ready = StartEmpty(env) && MakeAssets(env) && SpawnTerrain(false) &&
                Label(spawned.owner, CommandLabel) &&
                assets->UseMaterial(GetWorld(), spawned.owner, GrassMaterialId) && SaveAndClose();
    }

    ~GrassCommandScene() {
        service.SetGrassRenderer(nullptr);
    }

    // 쓰기 구간은 에셋을 만드는 동안만 쥔다. 레벨 저장이 자기 구간을 연다.
    bool MakeAssets(AssetEnv& env) noexcept {
        auto begun = level.base.session.BeginWrite();
        if (!begun) {
            return false;
        }

        auto created = UniquePtr<GrassAssets>::TryMake(
            env.allocator, env, Packages(), begun.Value().Lock(), level.base.hooks, tokens);
        if (!created) {
            return false;
        }

        assets = Move(created.Value());
        return assets->ready;
    }

    template <typename... Args>
    int32 Grass(const Args&... args) noexcept {
        const StringView given[] = {args...};
        return Run(&RunTerrainGrassCommand, Span<const StringView>(given));
    }

    // 저장된 레벨에 grass map이 있는지다.
    bool HasSavedGrass() noexcept {
        if (!OpenLevel()) {
            return false;
        }

        const TerrainInfo* info = Subsystem().FindInfo(OpsTerrainGuid());
        const bool has =
            info != nullptr && ReadGrass(GetWorld(), info->FindComponent(IntVec2{})).map;
        return level.levels->Close(true).IsOk() && has;
    }

    Array<AssetTypeHookRegistration> tokens;
    UniquePtr<GrassAssets> assets;
    bool ready = false;
};

} // namespace

TEST(TerrainGrassCommand_Options) {
    TerrainGrassOptions given;
    REQUIRE(!ReadOptions(given, CommandLevel, StringView("--rebuild")));
    CHECK(given.level == "/Game/Maps/Main" && given.isRebuild);
    TerrainGrassOptions plain;
    REQUIRE(!ReadOptions(plain, CommandLevel));
    CHECK(!plain.isRebuild);
    CHECK(IsWrong<TerrainGrassOptions>("--level", StringView("--rebuild")));
    CHECK(IsWrong<TerrainGrassOptions>("--rebuild", CommandLevel, StringView("--rebuild=1")));
    CHECK(
        IsWrong<TerrainGrassOptions>("--terrain=Alps", CommandLevel, StringView("--terrain=Alps")));
}

TEST(TerrainGrassCommand_BuildsAndSaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassCommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Grass(StringView("--rebuild")) == CommandMisused);
    CHECK(scene.Said("usage: --run=terrain-grass"));

    // 그릴 수 없는 프로세스다.
    CHECK(scene.Grass(CommandLevel) == CommandFailed);
    CHECK(scene.Said("no renderer") && !scene.HasSavedGrass());

    scene.service.SetGrassRenderer(&renderer);
    CHECK(scene.Grass(CommandLevel) == CommandDone);
    CHECK(scene.capture.out.View().Contains("updated 1 grass maps"));
    CHECK(scene.HasSavedGrass());
    const uint32 begins = renderer.begins;
    CHECK(scene.Grass(CommandLevel) == CommandDone);
    CHECK(scene.capture.out.View().Contains("not saved") && renderer.begins == begins);
    CHECK(scene.Grass(CommandLevel, StringView("--rebuild")) == CommandDone);
    CHECK(renderer.begins > begins);

    // 만들지 못하면 어느 지형의 무엇인지 말한다.
    renderer.isRefusingAll = true;
    CHECK(scene.Grass(CommandLevel, StringView("--rebuild")) == CommandFailed);
    CHECK(scene.Said("component (0, 0) of 'Alps': its terrain is hidden"));
    CHECK(scene.Said("1 grass maps of /Game/Maps/Main could not be built"));
}

} // namespace rocks::test::terrain_editor::grass_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
