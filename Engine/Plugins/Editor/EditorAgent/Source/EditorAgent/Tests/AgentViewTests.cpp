#include <Base/Compiler.h>

// 에이전트에게 레벨의 그림을 주는 도구의 시험이다(Docs/Design/EditorAgent/02-AssistantChat.ko.md
// 2.9절): 시점 고르기, 답 미루기, 다 읽기 전의 그림, 게임 화면, 닫힌 레벨, 거둔 부름.
#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/Tests/EditorLevelSessionTestSupport.h>

#include "../Private/AgentTools.h"
#include "../Private/AgentViewCamera.h"
#include "AgentFakePainter.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace agent_view_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AgentCallStatus;
using editor::AgentFinishedCall;
using editor::AgentTools;
using editor::AgentViewProgress;
using editor::AgentViewQueue;
using editor::SceneViewCamera;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;

namespace {

constexpr uint64 Agent = 1;
constexpr double Tolerance = 1.0e-3;

struct FakeTryout final : editor::ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return running;
    }

    bool running = false;
};

bool IsNear(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() < Tolerance;
}

SceneViewCamera UserView() noexcept {
    SceneViewCamera view;
    view.location = Vec3d(100.0, 0.0, 200.0);
    view.rotation = Rotator<double>(-20.0, 45.0, 0.0);
    view.fovDegrees = 80.0;
    view.size = IntVec2(1000, 500);
    return view;
}

struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : level(env), tools(env.allocator), finished(env.allocator), out(env.allocator) {
    }

    bool Start(AssetEnv& env) noexcept {
        if (!level.Start(env) || !level.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        painter.user = UserView();
        tools.SetEditor({.levels = level.levels.Get(),
                         .assets = &level.base.session,
                         .types = &env.types,
                         .tryout = &tryout,
                         .painter = &painter});
        return Call("state", "{}") == AgentCallStatus::Done;
    }

    AgentCallStatus Call(StringView name, StringView arguments) noexcept {
        out.Clear();
        JsonDocument json(out.GetAllocator());
        CHECK(json.Parse(arguments).Succeeded());
        return tools.Call(
            {.connection = Agent, .ticket = ++ticket, .name = name, .arguments = json.Root()}, out);
    }

    bool Defers(StringView arguments) noexcept {
        return Call("view", arguments) == AgentCallStatus::Deferred && out.View().IsEmpty();
    }

    // now ms에 프레임 하나를 돈다. 끝난 답이 하나 왔으면 참이다.
    bool Frame(uint64 now) noexcept {
        const usize before = finished.Size();
        tools.UpdateViews(now, finished);
        return finished.Size() == before + 1;
    }

    const AgentFinishedCall& Last() const noexcept {
        return finished[finished.Size() - 1];
    }

    LevelScene level;
    agent_view_test::FakePainter painter;
    FakeTryout tryout;
    AgentTools tools;
    Array<AgentFinishedCall> finished;
    StringBuilder<4096> out;
    uint64 ticket = 0;
};

} // namespace

TEST(AgentViewCamera_FollowsTheUserUnlessTold) {
    const Optional<SceneViewCamera> user(UserView());
    auto shot = editor::MakeAgentViewShot({.side = 800}, user);
    REQUIRE(shot);
    CHECK(shot.Value().size == IntVec2(800, 400));
    CHECK(shot.Value().camera.IsPerspective() && shot.Value().camera.fovDegrees == 80.0);
    CHECK(IsNear(shot.Value().camera.ViewLocation(), Vec3d(100.0, 0.0, 200.0)));

    SystemAllocator allocator;
    StringBuilder<128> line(allocator);
    editor::WriteAgentView(shot.Value(), line);
    CHECK(line.View() == "800x400 from @100,0,200 rot [-20,45,0] fov 80");

    editor::AgentViewWish wish;
    wish.at = Vec3d(1.0, 2.0, 3.0);
    wish.rotation = Rotator<double>(0.0, 90.0, 0.0);
    wish.side = 64;
    shot = editor::MakeAgentViewShot(wish, user);
    REQUIRE(shot);
    CHECK(IsNear(shot.Value().camera.ViewLocation(), Vec3d(1.0, 2.0, 3.0)));
    CHECK(IsNear(shot.Value().camera.ViewRotation().Vector(), Vec3d(0.0, 1.0, 0.0)));

    // 유한하지 않은 자리는 거절한다.
    wish.at = Vec3d(NumericLimits<double>::Max() * 2.0, 0.0, 0.0);
    CHECK(!editor::MakeAgentViewShot(wish, user));
}

TEST(AgentViewCamera_FocusLooksAlongTheView) {
    const Vec3d center(500.0, 0.0, 0.0);
    editor::AgentViewWish wish;
    wish.focus = Box<double>(center - Vec3d(50.0, 50.0, 50.0), center + Vec3d(50.0, 50.0, 50.0));
    wish.side = 768;
    const auto shot = editor::MakeAgentViewShot(wish, UserView());
    REQUIRE(shot);
    const Vec3d eye = shot.Value().camera.ViewLocation();
    const Vec3d forward = shot.Value().camera.ViewRotation().Vector();
    // 상자의 가운데가 화면의 가운데에 오고 상자 밖에서 본다.
    const double distance = (center - eye).Length();
    CHECK(distance > 100.0);
    CHECK(IsNear(eye + forward * distance, center));

    // 사용자의 화면을 몰라도 그린다.
    const auto alone = editor::MakeAgentViewShot(wish, {});
    REQUIRE(alone);
    CHECK(alone.Value().size == IntVec2(768, 432));
    CHECK(alone.Value().camera.ViewLocation().z > 50.0);
}

TEST(AgentViewCamera_KeepsAnOrthographicView) {
    SceneViewCamera user = UserView();
    user.rotation = editor::EditorViewportOrthoRotation(editor::EditorViewportType::Front);
    user.orthoWidth = 1500.0;
    auto shot = editor::MakeAgentViewShot({.side = 500}, user);
    REQUIRE(shot);
    CHECK(shot.Value().camera.type == editor::EditorViewportType::Front);
    CHECK(math::Abs(shot.Value().camera.OrthoUnitsPerPixel() * 500.0 - 1500.0) < Tolerance);
    // 자리를 말하면 원근이다.
    shot = editor::MakeAgentViewShot({.at = Vec3d(), .side = 500}, user);
    REQUIRE(shot);
    CHECK(shot.Value().camera.IsPerspective());
}

TEST(AgentView_AnswersWhenDrawn) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(!scene.tools.HasViews());
    REQUIRE(scene.Defers("{}"));
    CHECK(scene.tools.HasViews());
    CHECK(!scene.Frame(10));
    CHECK(scene.painter.starts == 1 && scene.painter.size == IntVec2(768, 384));
    CHECK(!scene.Frame(20));
    // 읽는 것이 남았으면 더 기다린다.
    scene.painter.progress = AgentViewProgress::Partial;
    CHECK(!scene.Frame(30));

    // 그 사이에 사용자가 놓은 것은 답에 적는다.
    REQUIRE(!scene.level.Spawn().IsNull());
    scene.painter.progress = AgentViewProgress::Ready;
    REQUIRE(scene.Frame(40));
    CHECK(scene.Last().ticket == scene.ticket && !scene.Last().failed);
    CHECK(!scene.Last().image.IsEmpty());
    CHECK(scene.Last().text.View().StartsWith("768x384 from @100,0,200 rot [-20,45,0] fov 80\n"));
    CHECK(scene.Last().text.View().Contains("+#"));
    CHECK(!scene.Last().text.View().Contains("loading"));
    CHECK(!scene.tools.HasViews() && !scene.painter.isDrawing);
}

// 비치는 것이 없으면 그렇다고 적는다. 까만 그림만으로는 고장과 가릴 수 없다.
TEST(AgentView_TellsWhenNothingIsLit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    for (const uint8 brightness : {uint8{0}, uint8{40}}) {
        scene.painter.brightness = brightness;
        REQUIRE(scene.Defers("{}"));
        CHECK(!scene.Frame(10));
        scene.painter.progress = AgentViewProgress::Ready;
        REQUIRE(scene.Frame(20));
        CHECK(!scene.Last().failed && !scene.Last().image.IsEmpty());
        CHECK(scene.Last().text.View().Contains("nothing lit is in view") == (brightness == 0));
    }
}

TEST(AgentView_DoesNotWaitForever) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Defers("{}"));
    REQUIRE(scene.Defers(R"({"size":9999})"));
    CHECK(!scene.Frame(100));
    scene.painter.progress = AgentViewProgress::Partial;
    CHECK(!scene.Frame(99 + AgentViewQueue::MaxWaitMilliseconds));
    // 덜 읽은 그림을 주고 그렇다고 적는다. 같은 프레임에 다음 것을 시작한다.
    REQUIRE(scene.Frame(100 + AgentViewQueue::MaxWaitMilliseconds));
    CHECK(!scene.Last().failed && scene.Last().text.View().Contains("still loading"));
    CHECK(scene.painter.starts == 2 && scene.painter.size.x == 1568);
    // 한 번도 그리지 못하면 실패다.
    REQUIRE(scene.Frame(100 + AgentViewQueue::MaxWaitMilliseconds * 2));
    CHECK(scene.Last().failed && scene.Last().image.IsEmpty());
    CHECK(!scene.painter.isDrawing);
}

TEST(AgentView_FocusesAnObject) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Call("edit", R"({"ops":[{"op":"spawn","type":"Actor","label":"Base",)"
                               R"("at":[500,0,0]}]})") == AgentCallStatus::Done);
    StringView before;
    StringView after;
    REQUIRE(scene.out.View().Split("created #", before, after));
    StringBuilder<64> ask(env.allocator);
    ask.AppendFormat("{{\"focus\":\"#{}\",\"rot\":[0,0,0]}}", after.SliceBytes(0, after.Find(" ")));
    REQUIRE(scene.Defers(ask.View()));
    CHECK(!scene.Frame(1));
    const Vec3d eye = scene.painter.camera.ViewLocation();
    CHECK(eye.x < 500.0 && math::Abs(eye.y) < Tolerance && math::Abs(eye.z) < Tolerance);

    CHECK(scene.Call("view", R"({"focus":999})") == AgentCallStatus::Failed);
    CHECK(scene.out.View().Contains("#999 does not exist"));
    // 이름이나 목록을 주면 번호를 얻는 길을 알린다.
    CHECK(scene.Call("view", R"({"focus":"Ball"})") == AgentCallStatus::Failed);
    CHECK(scene.out.View().Contains("Ball is not an object ID"));
    CHECK(scene.Call("view", R"({"focus":["Ball"]})") == AgentCallStatus::Failed);
    CHECK(scene.out.View().Contains("focus must be an object ID (a number such as 12)"));
    CHECK(scene.Call("view", R"({"at":[1,2]})") == AgentCallStatus::Failed);
    CHECK(scene.Call("view", R"({"rot":"up"})") == AgentCallStatus::Failed);
}

TEST(AgentView_ShowsTheRunningGame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    scene.tryout.running = true;
    REQUIRE(scene.Defers("{}"));
    // 게임이 아직 아무것도 보이지 않는다.
    REQUIRE(scene.Frame(1));
    CHECK(scene.Last().failed);

    SceneViewCamera game = UserView();
    game.size = IntVec2(1536, 768);
    scene.painter.shown = game;
    REQUIRE(scene.Defers("{}"));
    REQUIRE(scene.Frame(2));
    CHECK(!scene.Last().failed && scene.painter.starts == 0);
    CHECK(scene.Last().text.View().StartsWith("the running game, 768x384 from @100,0,200"));

    // 자리를 말하면 레벨을 그린다.
    REQUIRE(scene.Defers(R"({"at":[0,0,0]})"));
    CHECK(!scene.Frame(3));
    CHECK(scene.painter.starts == 1);
}

TEST(AgentView_EndsWithTheLevelOrTheCall) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Defers("{}"));
    CHECK(!scene.Frame(1));
    scene.tools.Cancel(scene.ticket);
    CHECK(!scene.painter.isDrawing && !scene.tools.HasViews());

    REQUIRE(scene.Defers("{}"));
    CHECK(!scene.Frame(2));
    CHECK(scene.painter.isDrawing);
    REQUIRE(scene.level.levels->Open(FixedId(OtherLevelId)));
    CHECK(!scene.painter.isDrawing);
    REQUIRE(scene.Frame(3));
    CHECK(scene.Last().failed && scene.Last().text.View().Contains("The level was closed"));

    // 그리는 쪽이 없으면 바로 말한다.
    scene.tools.SetEditor({.levels = scene.level.levels.Get()});
    CHECK(scene.Call("view", "{}") == AgentCallStatus::Failed);
}

} // namespace agent_view_tests_file

#endif
