#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/Tryout/TryoutGameScreen.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/IntVector.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>
#include <World/Streaming/StreamingSource.h>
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

// 지금 게임 World가 모으는 스트리밍 소스가 누구의 것인지다.
struct StreamedViews {
    int ejected = 0;
    int players = 0;
};

StreamedViews StreamedViewsOf(Allocator& allocator, TryoutSession& session) noexcept {
    StreamedViews views;
    World* const world = CurrentWorldOf(session);
    CHECK(world != nullptr);
    Array<StreamingSource> sources(allocator);
    if (world == nullptr || !world->CollectStreamingSources(sources)) {
        CHECK(false);
        return views;
    }

    for (const StreamingSource& source : sources) {
        if (!source.owner.IsNull()) {
            ++views.players;
            continue;
        }

        ++views.ejected;
        // 자리의 카메라다(EjectingSlot::EjectedViewPoint).
        CHECK(source.location == Vec3d(1.0, 2.0, 3.0));
        const Vec3d forward = source.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
        CHECK(Dot(forward, Rotator<double>(0.0, 45.0, 0.0).Vector()) > 0.9999);
        CHECK(source.targetState == StreamingSourceTargetState::Activated);
        CHECK(!source.blockOnSlowLoading);
    }

    return views;
}

// 게임이 받은 첫 플레이어의 시점이다(없으면 빈 값).
Optional<PlayerSceneView> SceneViewOf(TryoutSession& session) noexcept {
    Optional<PlayerSceneView> seen;
    (void)session.Client()->WithInstance([&seen](GameInstance& instance) noexcept {
        (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0), [&seen](LocalPlayer& player) {
            if (player.SceneView() != nullptr) {
                seen = *player.SceneView();
            }
        });
    });
    return seen;
}

// 첫 플레이어의 PlayerController가 아는 게임 화면 크기다(찾지 못하면 음수).
IntVec2 ViewportSizeOf(TryoutSession& session) noexcept {
    IntVec2 size(-1, -1);
    (void)session.Client()->WithInstance([&size](GameInstance& instance) noexcept {
        ObjectHandle controller;
        (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0), [&](LocalPlayer& player) {
            controller = player.PlayerControllerHandle();
        });
        World* const world = instance.CurrentWorld();
        if (world != nullptr) {
            (void)world->With<PlayerController>(controller, [&size](PlayerController& value) {
                value.GetViewportSize(size.x, size.y);
            });
        }
    });
    return size;
}

// 조종을 놓을 수 있는 레벨 viewport 자리다.
class EjectingSlot final : public editor::TryoutViewportSlot {
public:
    Result<void> ShowTryoutView(const SharedPtr<ui::Element>& view,
                                const SharedPtr<ui::Element>&) noexcept override {
        shown = view;
        return Result<void>::Success();
    }

    void HideTryoutView() noexcept override {
        ++hides;
        shown.Reset();
    }

    bool CanEjectTryoutView() const noexcept override {
        return true;
    }

    void EjectTryoutView(const Optional<editor::TryoutViewPoint>& at) noexcept override {
        shown.Reset();
        point = at;
    }

    editor::TryoutViewPoint EjectedViewPoint() const noexcept override {
        return {.location = Vec3d(1.0, 2.0, 3.0), .rotation = Rotator<double>(0.0, 45.0, 0.0)};
    }

    SharedPtr<ui::Element> shown;
    Optional<editor::TryoutViewPoint> point;
    int hides = 0;
};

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

// 조종 놓기와 잡기다(54.5절): 놓으면 플레이어가 보던 자리를 넘기고, 게임은 계속 돌고 카메라도 계속
// 읽는다. 잡으면 같은 화면이 돌아온다. 끝나기 전에 놓은 화면을 거둔다.
TEST(TryoutGameScreen_EjectsAndPossesses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    SceneViewRegistry views(env.allocator);
    TryoutViewports viewports(env.allocator);
    EjectingSlot slot;
    REQUIRE(viewports.Add(slot));
    {
        TryoutGameScreen screen(env.allocator, {.views = &views, .viewports = &viewports});
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(GameScreenSessionId + 1);
        args.hooks = &screen;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        CHECK(!screen.CanEject() && screen.Eject().Error() == ErrorCode::NotReady);
        REQUIRE(screen.Open(*session.Client()));
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        const SharedPtr<ui::Element> game = slot.shown;
        REQUIRE(game && screen.CanEject() && screen.HasCamera());

        REQUIRE(screen.Eject());
        CHECK(screen.IsEjected() && !screen.CanEject() && !slot.shown);
        REQUIRE(slot.point.HasValue());
        CHECK(slot.point.Value().location == screen.Camera()->view.location);
        CHECK(!screen.Input().IsFocused() && !screen.Input().IsMouseCaptured());
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        CHECK(session.State() == TryoutState::Running && screen.HasCamera());

        screen.Possess();
        CHECK(!screen.IsEjected() && slot.shown == game && slot.hides == 0);
        screen.LeaveEjected();
        CHECK(slot.shown == game);

        REQUIRE(screen.Eject());
        screen.LeaveEjected();
        CHECK(!screen.IsEjected() && slot.hides == 1);
        screen.Close();
        CHECK(slot.hides == 1);
        session.RequestStop();
        REQUIRE(session.Step());
    }

    viewports.Remove(slot);
}

// 플레이어가 보는 시점을 게임에 준다(Docs/Design/TouchInput 5.5절): 배치 전과 조종을 놓은 동안에는
// 없다. 화면 가운데의 광선은 카메라가 보는 쪽이다.
TEST(TryoutGameScreen_SharesTheSceneViewWithTheGame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    SceneViewRegistry views(env.allocator);
    TryoutViewports viewports(env.allocator);
    EjectingSlot slot;
    REQUIRE(viewports.Add(slot));
    {
        TryoutGameScreen screen(env.allocator, {.views = &views, .viewports = &viewports});
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(GameScreenSessionId + 3);
        args.hooks = &screen;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        REQUIRE(screen.Open(*session.Client()));
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        CHECK(screen.HasCamera() && !SceneViewOf(session));
        CHECK(ViewportSizeOf(session) == IntVec2(0, 0));

        REQUIRE(screen.View()->Arrange(ui::Geometry::Root({640.0f, 360.0f}, {})));
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        const Optional<PlayerSceneView> seen = SceneViewOf(session);
        REQUIRE(seen.HasValue());
        CHECK(seen->rectMin == Vec2() && seen->rectSize == Vec2(640.0f, 360.0f));
        CHECK(ViewportSizeOf(session) == IntVec2(640, 360));
        CHECK(seen->origin == screen.Camera()->view.location && seen->cursorOverWorld);
        Vec3d start;
        Vec3d direction;
        REQUIRE(seen->RayThrough({320.0f, 180.0f}, start, direction));
        const Vec3d forward = screen.Camera()->view.rotation.Vector();
        CHECK(Dot(direction, forward) > 0.9999);

        REQUIRE(screen.Eject());
        screen.Update(*session.Client());
        CHECK(!SceneViewOf(session));
        // 화면 크기는 장면을 보여 주지 않아도 남는다.
        CHECK(ViewportSizeOf(session) == IntVec2(640, 360));
        screen.Possess();
        screen.Update(*session.Client());
        CHECK(SceneViewOf(session).HasValue());

        REQUIRE(screen.View()->Arrange(ui::Geometry::Root({320.0f, 200.0f}, {})));
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        CHECK(ViewportSizeOf(session) == IntVec2(320, 200));

        screen.Close();
        session.RequestStop();
        REQUIRE(session.Step());
    }

    viewports.Remove(slot);
}

// Simulate다(54.6절): 카메라 자리를 넘기지 않고 처음부터 놓은 화면이다. 플레이어는 폰이 없고, 처음
// 잡을 때 놓은 화면이 보던 쪽을 보는 폰을 한 번 받는다.
TEST(TryoutGameScreen_StartsEjectedWithASpectator) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    SceneViewRegistry views(env.allocator);
    TryoutViewports viewports(env.allocator);
    EjectingSlot slot;
    REQUIRE(viewports.Add(slot));
    {
        TryoutGameScreen screen(env.allocator, {.views = &views, .viewports = &viewports});
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(GameScreenSessionId + 2);
        args.hooks = &screen;
        args.game.defaultMap.options = "?SpectatorOnly=1";
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        CHECK(screen.StartEjected().Error() == ErrorCode::NotReady);
        REQUIRE(screen.Open(*session.Client()));
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        CHECK(!screen.EjectedViewPoint().HasValue());
        REQUIRE(screen.StartEjected());
        CHECK(screen.IsEjected() && !slot.shown && !slot.point.HasValue());

        World* const world = CurrentWorldOf(session);
        REQUIRE(world != nullptr);
        const auto* gameplay = world->GetSubsystem<GameplayWorldSubsystem>();
        REQUIRE(gameplay != nullptr && gameplay->Controllers().Size() == 1);
        const ObjectHandle controller = gameplay->Controllers()[0];
        const auto hasPawn = [world, controller]() noexcept {
            auto pawn = world->With<Controller>(controller, [](Controller& value) noexcept {
                return !value.PawnHandle().IsNull();
            });
            return pawn && pawn.Value();
        };
        CHECK(!hasPawn());
        const Optional<editor::TryoutViewPoint> at = screen.EjectedViewPoint();
        REQUIRE(at.HasValue());
        CHECK(at->location == Vec3d(1.0, 2.0, 3.0));
        const auto join = [&session, &at]() noexcept {
            auto joined = session.Client()->WithInstance([&at](GameInstance& instance) noexcept {
                return instance.JoinSpectator(instance.LocalPlayerAt(0), at->location,
                                              at->rotation);
            });
            return joined && joined.Value();
        };
        CHECK(join());
        CHECK(hasPawn());
        auto yaw = world->With<Controller>(
            controller, [](Controller& value) noexcept { return value.ControlRotation().yaw; });
        CHECK(yaw && yaw.Value() == 45.0);
        // 들인 뒤에는 할 일이 없다.
        CHECK(!join());

        screen.Possess();
        CHECK(slot.shown && !screen.IsEjected());
        screen.Close();
        session.RequestStop();
        REQUIRE(session.Step());
    }

    viewports.Remove(slot);
}

// 놓은 동안에는 그 카메라 둘레의 셀을 읽고, 잡은 동안에는 플레이어 둘레의 셀을 읽는다(STD397). 놓은
// 채 맵을 옮겨도 이어진다.
TEST(TryoutGameScreen_StreamsAroundTheEjectedView) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    SceneViewRegistry views(env.allocator);
    TryoutViewports viewports(env.allocator);
    EjectingSlot slot;
    REQUIRE(viewports.Add(slot));
    {
        TryoutGameScreen screen(env.allocator, {.views = &views, .viewports = &viewports});
        TryoutSession session(env.allocator);
        TryoutStartArgs args = SessionArgs(GameScreenSessionId + 4);
        args.hooks = &screen;
        TryoutLevelBody body(env.allocator);
        REQUIRE(scene.Copy(body));
        REQUIRE(session.Start(Move(args), Move(body)));
        REQUIRE(screen.Open(*session.Client()));
        REQUIRE(session.Step());
        screen.Update(*session.Client());
        StreamedViews seen = StreamedViewsOf(env.allocator, session);
        CHECK(seen.ejected == 0 && seen.players == 1);

        REQUIRE(screen.Eject());
        seen = StreamedViewsOf(env.allocator, session);
        CHECK(seen.ejected == 1 && seen.players == 0);
        // 놓은 화면의 탭이 닫혀도 마지막에 보던 자리로 셀을 붙든다.
        viewports.Remove(slot);
        CHECK(!viewports.IsShown());
        seen = StreamedViewsOf(env.allocator, session);
        CHECK(seen.ejected == 1 && seen.players == 0);
        REQUIRE(viewports.Add(slot));
        World* const before = CurrentWorldOf(session);
        const ContextId beforeContext = before->Access().context;
        auto opened = session.Client()->WithInstance([](GameInstance& instance) noexcept {
            MapDesc next;
            next.name = "Next";
            return instance.OpenWorld(next);
        });
        REQUIRE(opened);
        REQUIRE(session.Step());
        REQUIRE(CurrentWorldOf(session) != nullptr);
        CHECK(CurrentWorldOf(session)->Access().context != beforeContext);
        seen = StreamedViewsOf(env.allocator, session);
        CHECK(seen.ejected == 1 && seen.players == 0);

        screen.Possess();
        seen = StreamedViewsOf(env.allocator, session);
        CHECK(seen.ejected == 0 && seen.players == 1);
        screen.Close();
        session.RequestStop();
        REQUIRE(session.Step());
    }

    viewports.Remove(slot);
}

// Simulate는 화면을 놓기 전, 시작할 때부터 편집 카메라 둘레의 셀을 읽는다(54.6절 7). 놓지 못하면
// 플레이어의 소스로 돌아간다. 구경하는 플레이어는 폰이 없어 낼 것이 없다.
TEST(TryoutGameScreen_StreamsAroundTheEditorCameraFromTheStart) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);

    for (const bool opens : {true, false}) {
        SceneViewRegistry views(env.allocator);
        TryoutViewports viewports(env.allocator);
        EjectingSlot slot;
        REQUIRE(viewports.Add(slot));
        {
            TryoutGameScreen screen(
                env.allocator, {.views = &views, .viewports = &viewports, .startsEjected = true});
            TryoutSession session(env.allocator);
            TryoutStartArgs args = SessionArgs(GameScreenSessionId + (opens ? 5 : 6));
            args.hooks = &screen;
            args.game.defaultMap.options = "?SpectatorOnly=1";
            TryoutLevelBody body(env.allocator);
            REQUIRE(scene.Copy(body));
            REQUIRE(session.Start(Move(args), Move(body)));
            StreamedViews seen = StreamedViewsOf(env.allocator, session);
            CHECK(seen.ejected == 1 && seen.players == 0);
            if (opens) {
                REQUIRE(screen.Open(*session.Client()));
            }

            REQUIRE(session.Step());
            screen.Update(*session.Client());
            // 화면을 열지 않았으면 놓을 수 없다.
            CHECK(screen.StartEjected().IsOk() == opens);
            seen = StreamedViewsOf(env.allocator, session);
            CHECK(seen.ejected == (opens ? 1 : 0) && seen.players == 0);
            screen.Close();
            session.RequestStop();
            REQUIRE(session.Step());
        }

        viewports.Remove(slot);
    }
}

} // namespace tryout_game_screen_tests_file
#endif
