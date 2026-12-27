#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/Tryout/TryoutGameScreen.h"

#include <Base/Compiler.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// Tryout 게임 화면 시험이다(Docs/Design/RocksStrata 53.3절): 세션의 게임 World에 view를 걸고
// 플레이어 카메라를 찾음, 맵을 옮기면 view가 새 World로 따라감, 닫으면 등록과 자리가 빔.
#if ROCKS_WITH_EDITOR_DATA

namespace tryout_game_screen_tests_file {

using namespace rocks;
using namespace rocks::tryout_session_test;
using asset_test::AssetEnv;
using editor::SceneViewRegistry;
using editor::TryoutGameScreen;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;
using editor::TryoutViewports;

namespace {

constexpr uint32 GameScreenSessionId = 5310;

World* CurrentWorldOf(TryoutSession& session) noexcept {
    World* world = nullptr;
    (void)session.Client()->WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    return world;
}

} // namespace

TEST(TryoutGameScreen_FollowsTheGameWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    SceneViewRegistry views(env.allocator);
    TryoutViewports viewports(env.allocator);
    // Engine이 hook을 가리키므로 세션보다 먼저 만든다.
    TryoutGameScreen screen(env.allocator, {.views = &views, .viewports = &viewports});
    TryoutSession session(env.allocator);
    TryoutStartArgs args = SessionArgs(GameScreenSessionId);
    args.hooks = &screen;
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    REQUIRE(session.Start(Move(args), Move(body)));
    REQUIRE(session.State() == TryoutState::Running);

    // 열기 전의 갱신은 아무 일도 없다.
    screen.Update(*session.Client());
    CHECK(views.Size() == 0);
    REQUIRE(screen.Open(*session.Client()));
    CHECK(screen.Open(*session.Client()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(screen.View() != nullptr);

    World* world = CurrentWorldOf(session);
    REQUIRE(world != nullptr);
    REQUIRE(session.Step());
    screen.Update(*session.Client());
    CHECK(views.Size() == 1 && views.ViewCount(*world) == 1);
    CHECK(screen.HasCamera());
    screen.Update(*session.Client());
    CHECK(views.Size() == 1);

    // 장면 렌더가 없으면 그릴 타깃이 없어 view를 내지 않는다.
    render::ViewDesc filled[1];
    CHECK(views.FillViews(*world, Span<render::ViewDesc>(filled)) == 0);
    CHECK(!screen.View()->HasImage());

    // 게임이 맵을 옮긴다.
    auto opened = session.Client()->WithInstance([](GameInstance& instance) noexcept {
        MapDesc next;
        next.name = "Next";
        return instance.OpenWorld(next);
    });
    REQUIRE(opened);
    REQUIRE(session.Step());
    screen.Update(*session.Client());
    world = CurrentWorldOf(session);
    REQUIRE(world != nullptr);
    CHECK(views.Size() == 1 && views.ViewCount(*world) == 1);

    screen.Close();
    CHECK(views.Size() == 0 && screen.View() == nullptr && !screen.HasCamera());
    screen.Close();
    session.RequestStop();
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped);
}

} // namespace tryout_game_screen_tests_file
#endif
