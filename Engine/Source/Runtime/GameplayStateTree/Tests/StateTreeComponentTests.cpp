#include "StateTreeComponentTestSupport.h"

#include <Base/InitializerList.h>

// StateTreeComponent의 시작·멈춤·콜백 안 부르기의 시험이다(Docs/Design/StateTree 12.6절, SR6b).
namespace rocks::test {

namespace state_tree_component_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using Status = StateTreeRunStatus;

constexpr const char* RunningWarning =
    "State Tree ({Asset}) of actor {Owner} is running and can't be changed";
constexpr const char* SchemaError =
    "State Tree ({Asset}) can't run on actor {Owner} because its schema is not a component "
    "schema";
constexpr const char* ReentrantError =
    "State Tree ({Asset}) can't be started from inside its own update";
constexpr const char* NotRunningWarning =
    "State Tree event is dropped because the tree is not running";
constexpr const char* NotStartedWarning = "State Tree ({Asset}) of actor {Owner} is not started";
constexpr const char* LostContextWarning =
    "State Tree ({Asset}) of actor {Owner} lost its context data and is not updated";
constexpr const char* DiscardedWarning =
    "State Tree ({Asset}) of actor {Owner} is stopped without exiting its states because its "
    "context data is gone";

} // namespace

TEST(StateTreeComponent_RunsWithItsActor) {
    BrainScene<> scene;
    REQUIRE(!scene.tree.Task(scene.tree.root, "T").IsNull());
    const TestCallLog& log = scene.tree.log;
    REQUIRE(scene.Open() && scene.Set());
    CHECK(scene.Status() == Status::Unset && !scene.Running() && log.Size() == 0);
    scene.Frames(1);
    CHECK(scene.Running() && scene.Status() == Status::Running && scene.Ticking());
    CHECK(scene.statuses.Took(Status::Running));
    CHECK(log.Count("T", TestCall::EnterState) == 1);
    const uint32 ticked = log.Count("T", TestCall::Tick);
    scene.Frames(3);
    CHECK(log.Count("T", TestCall::Tick) == ticked + 3);
    CHECK(log.Count("T", TestCall::ExitState) == 0 && scene.statuses.Took());

    REQUIRE(scene.game.Current().DestroyActor(scene.actor));
    scene.Frames(1);
    CHECK(log.Count("T", TestCall::ExitState) == 1);
    CHECK(scene.statuses.Took(Status::Stopped));
    CHECK(log.Count("T", TestCall::Tick) <= ticked + 4);
}

TEST(StateTreeComponent_StartsWhenAsked) {
    BrainScene<> scene;
    REQUIRE(!scene.tree.Task(scene.tree.root, "T").IsNull());
    const TestCallLog& log = scene.tree.log;
    REQUIRE(scene.Open());
    scene.Do([](StateTreeComponent& value) noexcept { value.SetStartLogicAutomatically(false); });
    // tree가 없으면 아무 일도 없다.
    scene.Start();
    CHECK(!scene.Running() && scene.statuses.Took());
    REQUIRE(scene.Set());
    scene.Frames(2);
    CHECK(!scene.Running() && log.Size() == 0 && !scene.Ticking());
    scene.Start();
    CHECK(scene.Running() && scene.statuses.Took(Status::Running));

    // 도는 중에 다시 시작하면 나갔다 들어온다. 상태는 그대로 Running이라 알리지 않는다.
    scene.Do([](StateTreeComponent& value) noexcept { value.RestartLogic(); });
    CHECK(log.Count("T", TestCall::ExitState) == 1);
    CHECK(log.Count("T", TestCall::EnterState) == 2);
    CHECK(scene.Running() && scene.statuses.Took());

    scene.Do([](StateTreeComponent& value) noexcept { value.Cleanup(); });
    CHECK(!scene.Running() && !scene.Ticking() && scene.Status() == Status::Unset);
    CHECK(log.Count("T", TestCall::ExitState) == 2 && scene.statuses.Took(Status::Stopped));
    scene.Stop();
    CHECK(scene.statuses.Took());
    const uint32 calls = log.Size();
    scene.Frames(2);
    CHECK(log.Size() == calls);
}

// 게임플레이 디버거에 보이는 글이다. tree의 글 자체는 StateTreeDescribe 시험이 본다.
TEST(StateTreeComponent_DescribesItsLogic) {
    BrainScene<> scene;
    REQUIRE(!scene.tree.Task(scene.tree.root, "T").IsNull());
    REQUIRE(scene.Open());
    const auto says = [&](StringView first, StringView last) noexcept {
        return scene.On([&](StateTreeComponent& value) noexcept {
            SystemAllocator allocator;
            String text(allocator);
            return value.DescribeLogic(text).IsOk() && text.View().StartsWith(first) &&
                   text.View().EndsWith(last);
        });
    };
    CHECK(says("State tree: none\n", "none\n"));
    REQUIRE(scene.Set());
    CHECK(says("Status: Not running\nState tree: ", "\n"));
    scene.Start();
    CHECK(says("Status: Running\nState tree: ", "\n  task: T\n"));
    scene.Do([](StateTreeComponent& value) noexcept { value.PauseLogic("test"); });
    CHECK(says("Paused\nStatus: Running\n", "\n  task: T\n"));
}

TEST(StateTreeComponent_SetStateTree) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    BrainScene<> scene;
    ActorTree foreign(TypeId{});
    ActorTree ai(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(foreign.ready && ai.ready && scene.Open());
    const SharedPtr<const StateTreeTemplate> own = scene.tree.Build();
    const SharedPtr<const StateTreeTemplate> wrong = foreign.Build();
    const SharedPtr<const StateTreeTemplate> derived = ai.Build();
    REQUIRE(own.Get() != nullptr && wrong.Get() != nullptr && derived.Get() != nullptr);
    const SharedPtr<const StateTreeTemplate> empty[1];
    scene.Do([&](StateTreeComponent& value) noexcept {
        CHECK(value.SchemaType() == TypeIdOf<StateTreeComponentSchema>());
        CHECK(value.SetStateTree(own));
        // 거부하면 앞의 tree가 남는다.
        CHECK(value.SetStateTree(wrong).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetStateTree(derived, empty).Error() == ErrorCode::InvalidArgument);
        CHECK(value.Tree().Get() == own.Get());
        // 파생 스키마도 받는다.
        CHECK(value.SetStateTree(derived) && value.Tree().Get() == derived.Get());
        CHECK(value.SetStateTree({}) && !value.Tree());
        CHECK(value.SetStateTree(own));
        value.StartLogic();
        CHECK(value.IsRunning());
        CHECK(value.SetStateTree(derived).Error() == ErrorCode::Busy);
        CHECK(value.Tree().Get() == own.Get());
        value.StopLogic("test");
        CHECK(value.SetStateTree({}));
        value.StartLogic();
        CHECK(!value.IsRunning());
    });
    CHECK(logs.Count(LogLevel::Error, SchemaError) == 1);
    CHECK(logs.Count(LogLevel::Warning, RunningWarning) == 1);
}

// 스스로 끝난 tree는 결과가 남고, 알림을 받은 쪽이 바로 다시 시작할 수 있다.
TEST(StateTreeComponent_RestartsFromTheNotification) {
    BrainScene<> scene;
    ProbeTask* const task = scene.tree.Get<ProbeTask>(scene.tree.Task(scene.tree.root, "T"));
    REQUIRE(task != nullptr);
    task->tickResult = Status::Succeeded;
    REQUIRE(!scene.tree
                 .Link(scene.tree.root, StateTreeTransitionTrigger::OnStateSucceeded,
                       StateTreeTransitionType::Succeeded)
                 .IsNull());
    REQUIRE(scene.Open() && scene.Set());
    scene.Frames(2);
    CHECK(!scene.Running() && scene.Status() == Status::Succeeded && !scene.Ticking());
    CHECK(scene.statuses.Took(Status::Running, Status::Succeeded));

    uint32 restarts = 0;
    REQUIRE(scene.On([&](StateTreeComponent& value) noexcept {
        return value.runStatusChanged
            .TryAddLambda([&](Status status) noexcept {
                if (status == Status::Succeeded && restarts == 0) {
                    ++restarts;
                    scene.Start();
                    CHECK(scene.Running());
                }
            })
            .IsOk();
    }));
    scene.Start();
    scene.Frames(4);
    CHECK(restarts == 1 && !scene.Running());
    CHECK(scene.statuses.Took(Status::Running, Status::Succeeded, Status::Running,
                              Status::Succeeded));
}

// 노드 콜백 안에서 멈추면 그 갱신의 끝에 멈춘다. 시작과 바꾸기는 거부한다.
TEST(StateTreeComponent_CallsFromNodes) {
    for (const TestCall at : {TestCall::EnterState, TestCall::Tick}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        BrainScene<> scene;
        ActionAt action(at, [&](StateTreeExecutionContext&) noexcept {
            scene.Do([](StateTreeComponent& value) noexcept {
                CHECK(value.IsRunning());
                value.StartLogic();
                CHECK(value.SetStateTree({}).Error() == ErrorCode::Busy);
                value.StopLogic("test");
                CHECK(!value.IsRunning() && value.RunStatus() == Status::Running);
                value.StopLogic("again");
            });
        });
        ProbeTask* const task = scene.tree.Get<ProbeTask>(scene.tree.Task(scene.tree.root, "T"));
        REQUIRE(task != nullptr);
        task->callback = &action;
        REQUIRE(scene.Open() && scene.Set());
        scene.Frames(3);
        CHECK(action.Done() && !scene.Running() && !scene.Ticking());
        CHECK(scene.tree.log.Count("T", TestCall::EnterState) == 1);
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
        CHECK(scene.tree.log.Count("T", TestCall::Tick) == (at == TestCall::Tick ? 1 : 0));
        CHECK(logs.Count(LogLevel::Error, ReentrantError) == 1);
        CHECK(logs.Count(LogLevel::Warning, RunningWarning) == 1);
        CHECK(at == TestCall::Tick ? scene.statuses.Took(Status::Running, Status::Stopped)
                                   : scene.statuses.Took(Status::Stopped));
        // 다시 시작할 수 있다. action이 scene보다 먼저 사라지므로 그 전에 나간다.
        scene.Start();
        CHECK(scene.Running());
        scene.Stop();
    }
}

TEST(StateTreeComponent_ContextIsNeeded) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    BrainScene<StateTreeAiComponent> scene(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(!scene.tree.Task(scene.tree.root, "T").IsNull());
    REQUIRE(scene.game.Start());
    const ObjectHandle pawn = scene.game.Spawn<Pawn>();
    const ObjectHandle controller = scene.game.SpawnController(pawn);
    const TestCallLog& log = scene.tree.log;
    // AI Controller가 없는 Actor다.
    REQUIRE(scene.Open() && scene.Set());
    scene.Frames(1);
    CHECK(!scene.Running() && !scene.Ticking() && log.Size() == 0);
    CHECK(logs.Count(LogLevel::Warning, NotStartedWarning) == 1);
    CHECK(!scene.Send() && logs.Count(LogLevel::Warning, NotRunningWarning) == 1);

    REQUIRE(scene.Open(controller) && scene.Set());
    scene.Do([](StateTreeAiComponent& value) noexcept {
        CHECK(value.SchemaType() == TypeIdOf<StateTreeAiComponentSchema>());
    });
    scene.Frames(2);
    CHECK(scene.Running() && scene.statuses.Took(Status::Running));

    // Pawn을 놓으면 Tick을 끈다. 멈추면 놓은 Pawn으로 나간다.
    CHECK(scene.game.Current().With<AiController>(
        controller, [](AiController& value) noexcept { value.SetStopAiLogicOnUnpossess(false); }));
    CHECK(scene.game.Current().With<Controller>(
        controller, [](Controller& value) noexcept { value.UnPossess(); }));
    const uint32 calls = log.Size();
    scene.Frames(3);
    CHECK(log.Size() == calls && !scene.Ticking() && scene.Running());
    CHECK(logs.Count(LogLevel::Warning, LostContextWarning) == 1);
    scene.Stop();
    CHECK(!scene.Running() && scene.Status() == Status::Unset);
    CHECK(log.Count("T", TestCall::ExitState) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
    CHECK(scene.statuses.Took(Status::Stopped));

    // 다시 맡으면 처음부터 시작할 수 있다.
    CHECK(scene.game.Current().With<Controller>(
        controller, [&](Controller& value) noexcept { return value.Possess(pawn); }));
    scene.Start();
    CHECK(scene.Running() && log.Count("T", TestCall::EnterState) == 2);

    // 놓은 Pawn이 사라졌으면 나가지 못하고 버린다. 맡은 채로 없애면 controller도 사라진다.
    CHECK(scene.game.Current().With<Controller>(
        controller, [](Controller& value) noexcept { value.UnPossess(); }));
    REQUIRE(scene.game.Current().DestroyActor(pawn));
    scene.Frames(2);
    CHECK(scene.Running());
    scene.Stop();
    CHECK(!scene.Running() && scene.Status() == Status::Unset);
    CHECK(log.Count("T", TestCall::ExitState) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 1);
    CHECK(scene.statuses.Took(Status::Running, Status::Stopped));
}

// 난수 seed는 Actor마다, 시작마다 다르고 컴포넌트가 정한 것이다.
TEST(StateTreeComponent_RandomSeed) {
    BrainScene<> scene;
    REQUIRE(scene.Open());
    const SharedPtr<const StateTreeTemplate> templ = scene.tree.Build();
    REQUIRE(templ.Get() != nullptr);
    const ObjectHandle first = scene.brain;
    REQUIRE(scene.Open());
    const auto seed = [&](ObjectHandle brain) noexcept {
        auto value = scene.game.Current().With<StateTreeComponent>(
            brain, [&](StateTreeComponent& tree) noexcept {
                CHECK(tree.Tree() || tree.SetStateTree(templ));
                tree.StartLogic();
                return tree.InstanceData().ExecutionState().random.GetState().seed;
            });
        CHECK(value);
        return value ? value.Value() : 0;
    };
    const uint64 firstSeed = seed(first);
    const uint64 secondSeed = seed(scene.brain);
    CHECK(firstSeed != secondSeed && firstSeed != StateTreeDefaultRandomSeed);
    CHECK(seed(first) != firstSeed);
}

} // namespace state_tree_component_tests_file

} // namespace rocks::test
