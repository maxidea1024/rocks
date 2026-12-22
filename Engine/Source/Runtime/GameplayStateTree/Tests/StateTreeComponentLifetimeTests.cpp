#include "StateTreeComponentTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTreeTestFixtures/TestDataCallback.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// StateTreeComponent가 도는 도중에 멈춤, 메시지, 파괴, 꺼짐이 겹치는 경우의 시험이다(Docs/Design/
// StateTree 12.6절, SR6b).
namespace rocks::test {

namespace state_tree_component_lifetime_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using Status = StateTreeRunStatus;

constexpr const char* LostContextWarning =
    "State Tree ({Asset}) of actor {Owner} lost its context data and is not updated";
constexpr const char* DiscardedWarning =
    "State Tree ({Asset}) of actor {Owner} is stopped without exiting its states because its "
    "context data is gone";
constexpr const char* EndingWarning =
    "State Tree ({Asset}) is not started because its component is leaving the world";

// brain에 이름 Heard인 메시지를 듣고 보낸다.
struct Listener {
    bool Listen(BrainScene<>& scene) noexcept {
        auto made = scene.game.engine->Names().TryIntern("Heard");
        if (!made) {
            return false;
        }

        name = made.Value();
        return scene.On([this](StateTreeComponent& value) noexcept {
            return value
                .RegisterMessageObserver(
                    name, {},
                    AiMessageObserver::CreateLambda(
                        [this](BrainComponent&, const AiMessage&) noexcept { ++heard; }))
                .IsOk();
        });
    }

    void Tell(BrainScene<>& scene) noexcept {
        scene.Do([this](StateTreeComponent& value) noexcept {
            AiMessage message;
            message.messageName = name;
            value.HandleMessage(message);
        });
    }

    Name name;
    uint32 heard = 0;
};

} // namespace

// 나가는 노드에는 파괴를 기다리는 주인도 있는 것이다.
TEST(StateTreeComponentLifetime_ExitSeesTheDyingActor) {
    BrainScene<> scene;
    bool seen = false;
    ActionAt action(TestCall::ExitState, [&](StateTreeExecutionContext& context) noexcept {
        const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(context);
        CHECK(access.GetWorld().IsPendingDestroy(scene.actor));
        seen = access.Owner() == scene.actor && access.IsValid(scene.actor);
    });
    ProbeTask* const task = scene.Quiet("T");
    REQUIRE(task != nullptr);
    task->callback = &action;
    REQUIRE(scene.Open() && scene.Set());
    scene.Frames(1);
    REQUIRE(scene.Running());
    REQUIRE(scene.game.Current().DestroyActor(scene.actor));
    scene.Frames(1);
    CHECK(action.Done() && seen);
}

// Pawn을 놓을 때의 기본 정리도 그 Pawn으로 나간다.
TEST(StateTreeComponentLifetime_UnPossessExits) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    BrainScene<StateTreeAiComponent> scene(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(!scene.tree.Task(scene.tree.root, "T").IsNull());
    REQUIRE(scene.game.Start());
    const ObjectHandle pawn = scene.game.Spawn<Pawn>();
    REQUIRE(scene.Open(scene.game.SpawnController(pawn)) && scene.Set());
    // controller가 시작한 뒤에 붙인 컴포넌트라 brain으로 정해 준다.
    auto chosen = scene.game.Current().With<AiController>(
        scene.actor, [&](AiController& value) noexcept { return value.SetBrain(scene.brain); });
    REQUIRE(chosen);
    scene.Frames(1);
    REQUIRE(scene.Running());
    CHECK(scene.game.Current().With<Controller>(
        scene.actor, [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(!scene.Running() && scene.tree.log.Count("T", TestCall::ExitState) == 1);
    CHECK(scene.statuses.Took(Status::Running, Status::Stopped));
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
}

// 다시 시작하느라 나가는 노드가 멈추라고 하면, 새로 들어간 뒤 바로 멈춘다.
TEST(StateTreeComponentLifetime_StopWhileRestarting) {
    BrainScene<> scene;
    ActionAt action(TestCall::ExitState,
                    [&](StateTreeExecutionContext&) noexcept { scene.Stop(); });
    ProbeTask* const task = scene.tree.Get<ProbeTask>(scene.tree.Task(scene.tree.root, "T"));
    REQUIRE(task != nullptr);
    task->callback = &action;
    REQUIRE(scene.Open() && scene.Set());
    scene.Frames(1);
    REQUIRE(scene.Running());
    scene.Do([](StateTreeComponent& value) noexcept { value.RestartLogic(); });
    CHECK(action.Done() && !scene.Running() && !scene.Ticking());
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) ==
          scene.tree.log.Count("T", TestCall::EnterState));
    CHECK(scene.Status() == Status::Unset);
}

// 멈춤을 들은 쪽이 다시 시작해도, 월드에서 빠지는 컴포넌트는 시작하지 않는다.
TEST(StateTreeComponentLifetime_NoRestartWhileEnding) {
    for (const bool withActor : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        BrainScene<> scene;
        REQUIRE(scene.Quiet("T") != nullptr);
        REQUIRE(scene.Open() && scene.Set());
        scene.Frames(1);
        REQUIRE(scene.On([&](StateTreeComponent& value) noexcept {
            return value.runStatusChanged
                .TryAddLambda([&](Status status) noexcept {
                    if (status == Status::Stopped) {
                        scene.Start();
                    }
                })
                .IsOk();
        }));
        REQUIRE(withActor ? scene.game.Current().DestroyActor(scene.actor).IsOk()
                          : scene.game.Current().DestroyComponent(scene.brain).IsOk());
        scene.Frames(1);
        CHECK(scene.tree.log.Count("T", TestCall::EnterState) == 1);
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
        CHECK(logs.Count(LogLevel::Warning, EndingWarning) == 1);
    }
}

// 노드 콜백 안에서나 일시정지 중에 온 메시지도, 잘 tree가 다음 frame에 듣는다.
TEST(StateTreeComponentLifetime_MessagesWakeTheTree) {
    BrainScene<> scene;
    Listener listener;
    ActionAt action(TestCall::EnterState,
                    [&](StateTreeExecutionContext&) noexcept { listener.Tell(scene); });
    ProbeTask* const task = scene.Quiet("T");
    REQUIRE(task != nullptr);
    task->callback = &action;
    REQUIRE(scene.Open() && scene.Set() && listener.Listen(scene));
    // 도는 중이 아니면 버린다.
    listener.Tell(scene);
    CHECK(scene.On(
        [](StateTreeComponent& value) noexcept { return value.PendingMessageCount() == 0; }));
    scene.Frames(3);
    CHECK(action.Done() && listener.heard == 1 && !scene.Ticking());

    scene.Do([](StateTreeComponent& value) noexcept { value.PauseLogic("test"); });
    listener.Tell(scene);
    scene.Frames(2);
    CHECK(listener.heard == 1 && !scene.Ticking());
    scene.Do(
        [](StateTreeComponent& value) noexcept { static_cast<void>(value.ResumeLogic("test")); });
    scene.Frames(2);
    CHECK(listener.heard == 2 && !scene.Ticking() && scene.Running());
    // action이 scene보다 먼저 사라지므로 그 전에 나간다.
    scene.Stop();
}

// 필수 외부 data가 사라지면 돌지 않지만 실행은 남는다. 멈출 수 있고, 다시 생기면 이어 돈다.
TEST(StateTreeComponentLifetime_ExternalDataLost) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    BrainScene<> scene;
    TestExternalDataTask* const task = scene.tree.AddTask<TestExternalDataTask>("XT");
    REQUIRE(task != nullptr);
    task->firstType = GeneratedType<SceneComponent>::Id();
    task->firstRequirement = StateTreeExternalDataRequirement::Required;
    REQUIRE(scene.game.Start());
    World& world = scene.game.Current();
    const ObjectHandle actor = scene.game.Spawn<Actor>();
    auto part = world.AddComponent<SceneComponent>(actor);
    REQUIRE(part && scene.Open(actor) && scene.Set());
    scene.Frames(1);
    REQUIRE(scene.Running());
    REQUIRE(world.DestroyComponent(part.Value()));
    CHECK(scene.Send());
    scene.Frames(2);
    CHECK(scene.Running() && scene.Status() == Status::Running && !scene.Ticking());
    CHECK(logs.Count(LogLevel::Warning, LostContextWarning) == 1);
    CHECK(scene.statuses.Took(Status::Running));

    REQUIRE(world.AddComponent<SceneComponent>(actor));
    CHECK(scene.Send());
    scene.Frames(2);
    CHECK(scene.Running() && logs.Count(LogLevel::Warning, LostContextWarning) == 1);
    scene.Stop();
    CHECK(!scene.Running() && scene.Status() == Status::Unset);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
    CHECK(scene.statuses.Took(Status::Stopped));
}

} // namespace state_tree_component_lifetime_tests_file

} // namespace rocks::test
