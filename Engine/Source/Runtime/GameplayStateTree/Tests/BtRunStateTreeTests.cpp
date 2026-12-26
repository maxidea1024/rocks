#include "BtRunStateTreeTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Tasks/StateTreeDelayTask.generated.h>
#include <StateTree/Tasks/StateTreeDelayTask.h>

// StateTree 하나를 돌리는 behavior tree task의 시험이다(Docs/Design/StateTree 12.9절, SR6e).
namespace rocks::test {

namespace bt_run_state_tree_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using state_tree_fixture::ProbeStopPoint;
using Status = StateTreeRunStatus;

constexpr const char* NoTreeWarning =
    "Behavior tree ({Asset}) task ({Node}) has no state tree to run";
constexpr const char* BuildError =
    "Behavior tree ({Asset}) task ({Node}) can't build its state tree: {Error}";
constexpr const char* SchemaError =
    "Behavior tree ({Asset}) task ({Node}) can't run State Tree ({StateTree}) because its schema "
    "is not a component schema";
constexpr const char* MissingContextError =
    "State Tree ({Asset}) is missing context data for actor {Owner} and will not update";
constexpr const char* DiscardedWarning =
    "State Tree ({Asset}) of actor {Owner} is stopped without exiting its states because its "
    "context data or its behavior tree is gone";
constexpr const char* LostContextWarning =
    "State Tree ({Asset}) of actor {Owner} lost its context data and is stopped";
constexpr int32 DefaultValue = 1;
constexpr int32 GivenValue = 20;
constexpr float LongInterval = 0.1f;
constexpr int LongIntervalFrames = 6;
constexpr int OneSecondFrames = 60;

// 노드가 본 문맥 Actor와 AI Controller다.
struct SeenActors {
    void Look(StateTreeExecutionContext& context) noexcept {
        actor = context.ContextDataByName(StateTreeComponentSchema::ActorName).Handle();
        ai = context.ContextDataByName(StateTreeAiComponentSchema::AiControllerName).Handle();
    }

    ObjectHandle actor;
    ObjectHandle ai;
};

} // namespace

// tree의 결과가 task의 결과다. 시작하면서 바로 끝나도 같다.
TEST(BtRunStateTree_FinishesWithTheTree) {
    for (const bool succeeds : {true, false}) {
        for (const bool immediately : {true, false}) {
            RunScene scene;
            REQUIRE(scene.ready && scene.AddRun() != nullptr);
            const Status result = succeeds ? Status::Succeeded : Status::Failed;
            scene.task->tickResult = result;
            scene.task->ticksBeforeResult = 3;
            if (immediately) {
                scene.task->stopIn = ProbeStopPoint::EnterState;
                scene.task->stopStatus = result;
            }

            REQUIRE(scene.Start());
            CHECK(scene.Reaches(succeeds ? StringView("Next") : StringView("Other")));
            CHECK(scene.Count(TestCall::EnterState) == 1);
            CHECK(scene.Count(TestCall::ExitState) == 1);
            CHECK(scene.Count(TestCall::Tick) == (immediately ? 0u : 4u));
        }
    }
}

// 밖에서 멈춘 tree는 실패한 것이다(UE와 같다).
TEST(BtRunStateTree_StoppedTreeFails) {
    RunScene scene;
    REQUIRE(scene.ready && scene.AddRun() != nullptr);
    scene.task->stopIn = ProbeStopPoint::Tick;
    scene.task->stopStatus = Status::Stopped;
    REQUIRE(scene.Start());
    CHECK(scene.Reaches("Other"));
}

// 간격마다 돌고, 그동안 지난 시간을 모두 넘긴다.
TEST(BtRunStateTree_TicksAtTheInterval) {
    RunScene scene;
    BtTaskRunStateTree* const run = scene.AddRun();
    REQUIRE(scene.ready && run != nullptr);
    run->interval = LongInterval;
    REQUIRE(scene.Start() && scene.Reaches("Run"));
    const uint32 before = scene.Count(TestCall::Tick);
    scene.world.Frames(OneSecondFrames);
    const uint32 ticks = scene.Count(TestCall::Tick) - before;
    CHECK(ticks >= 8 && ticks <= OneSecondFrames / LongIntervalFrames);

    RunScene delayed;
    const ObjectHandle node = delayed.tree.scene.Node<StateTreeDelayTask>(delayed.tree.tree, "D");
    BtTaskRunStateTree* const slow = delayed.AddRun();
    REQUIRE(delayed.ready && slow != nullptr);
    // 끝나지 않는 T와 함께 있어도 D가 끝나면 Root가 끝난다.
    REQUIRE(delayed.tree.scene.AddTask(delayed.tree.root, node));
    delayed.tree.Get<StateTreeDelayTask>(node)->instance.duration = 0.5f;
    slow->interval = LongInterval;
    REQUIRE(delayed.Start() && delayed.Reaches("Run"));
    delayed.world.Frames(OneSecondFrames / 3);
    CHECK(delayed.world.ActiveTasksAre(delayed.brain, "Run"));
    delayed.world.Frames(OneSecondFrames / 2 - OneSecondFrames / 3 + 2 * LongIntervalFrames);
    CHECK(delayed.world.ActiveTasksAre(delayed.brain, "Next"));
}

// 편차가 있으면 간격이 그 폭 안에서 달라진다.
TEST(BtRunStateTree_IntervalDeviation) {
    RunScene scene;
    BtTaskRunStateTree* const run = scene.AddRun();
    REQUIRE(scene.ready && run != nullptr);
    run->interval = LongInterval;
    run->randomDeviation = LongInterval / 2.0f;
    REQUIRE(scene.Start() && scene.Reaches("Run"));
    int shortest = OneSecondFrames;
    int longest = 0;
    int gap = 0;
    bool first = true;
    uint32 seen = scene.Count(TestCall::Tick);
    for (int frame = 0; frame < 3 * OneSecondFrames; ++frame) {
        scene.world.Frames(1);
        ++gap;
        const uint32 now = scene.Count(TestCall::Tick);
        if (now == seen) {
            continue;
        }

        seen = now;
        if (!first) {
            shortest = math::Min(shortest, gap);
            longest = math::Max(longest, gap);
        }

        first = false;
        gap = 0;
    }

    CHECK(shortest < longest);
    CHECK(shortest >= LongIntervalFrames / 2);
    CHECK(longest <= LongIntervalFrames + LongIntervalFrames / 2 + 1);
}

// task를 중단하면 tree의 상태를 나간다. 다시 실행하면 처음부터다.
TEST(BtRunStateTree_AbortStopsTheTree) {
    RunScene scene;
    REQUIRE(scene.ready && scene.AddRun() != nullptr && scene.Start() && scene.Reaches("Run"));
    scene.world.Frames(3);
    CHECK(scene.Count(TestCall::Tick) >= 2 && scene.Count(TestCall::ExitState) == 0);
    scene.world.StopTree(scene.brain);
    CHECK(scene.Count(TestCall::ExitState) == 1);
    CHECK(scene.tree.log.Find("T", TestCall::ExitState).status == Status::Stopped);

    const uint32 ticks = scene.Count(TestCall::Tick);
    scene.world.Frames(3);
    CHECK(scene.Count(TestCall::Tick) == ticks);
    REQUIRE(scene.Restart() && scene.Reaches("Run"));
    CHECK(scene.Count(TestCall::EnterState) == 2);
    CHECK(scene.tree.log.Find("T", TestCall::EnterState, 1).value == 0);
}

// 고른 매개변수만 에셋의 기본값을 바꾼다.
TEST(BtRunStateTree_Parameters) {
    for (const bool overrides : {true, false}) {
        RunScene scene;
        const Guid globals = state_tree_parameter_test::AddGlobals(scene.tree, DefaultValue);
        BtTaskRunStateTree* const run = scene.AddRun();
        REQUIRE(scene.ready && run != nullptr && globals != Guid{});
        REQUIRE(state_tree_parameter_test::FeedNode(scene.tree, globals, scene.task->id));
        REQUIRE(state_tree_parameter_test::MakeValueBag(scene.tree, GivenValue,
                                                        run->stateTree.parameters));
        if (overrides) {
            REQUIRE(run->stateTree.parameterOverrides.TryPushBack(
                state_tree_parameter_test::BagField(0)));
        }

        REQUIRE(scene.Start() && scene.Reaches("Run"));
        CHECK(scene.tree.log.Find("T", TestCall::EnterState).value ==
              (overrides ? GivenValue : DefaultValue));
    }
}

TEST(BtRunStateTree_NothingToRun) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    RunScene scene;
    REQUIRE(scene.ready && scene.behavior.AddRun(scene.main, "Run", {}) != nullptr);
    REQUIRE(scene.Start());
    CHECK(scene.Reaches("Other") && logs.Count(LogLevel::Warning, NoTreeWarning) == 1);
    CHECK(scene.Describes("Run", "state tree: None"));
}

// 돌릴 수 없는 tree는 behavior tree를 만들 때 알린다.
TEST(BtRunStateTree_BadTreeFailsTheBuild) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    RunScene foreign{TypeId{}};
    REQUIRE(foreign.ready && foreign.AddRun() != nullptr);
    CHECK(foreign.behavior.Build().Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, SchemaError) == 1);

    RunScene broken;
    REQUIRE(broken.ready);
    broken.tree.tree = broken.tree.scene.Tree(2);
    REQUIRE(broken.tree.UseSchema(GeneratedType<StateTreeComponentSchema>::Id()));
    REQUIRE(broken.AddRun() != nullptr);
    CHECK(!broken.behavior.Build());
    CHECK(logs.Count(LogLevel::Error, BuildError) == 1);
}

// 문맥 data는 StateTreeAiComponent와 같다. Pawn을 놓은 뒤 멈춰도 그 Pawn으로 나간다.
TEST(BtRunStateTree_ContextActors) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    RunScene scene(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(scene.ready && scene.AddRun() != nullptr);
    SeenActors entered;
    SeenActors exited;
    ActionAt enter(TestCall::EnterState,
                   [&](StateTreeExecutionContext& context) noexcept { entered.Look(context); });
    ActionAt exit(TestCall::ExitState,
                  [&](StateTreeExecutionContext& context) noexcept { exited.Look(context); });
    const ObjectHandle second = scene.tree.Task(scene.tree.root, "U");
    REQUIRE(!second.IsNull());
    scene.task->callback = &enter;
    scene.tree.Get<ProbeTask>(second)->callback = &exit;
    REQUIRE(scene.world.Start());
    World& world = scene.world.Current();
    auto pawn = world.SpawnActor<Pawn>();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(pawn && ai);
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { CHECK(value.Possess(pawn.Value())); }));
    REQUIRE(scene.Start(ai.Value()) && scene.Reaches("Run"));
    CHECK(entered.actor == pawn.Value() && entered.ai == ai.Value());
    REQUIRE(
        world.With<Controller>(ai.Value(), [](Controller& value) noexcept { value.UnPossess(); }));
    scene.world.StopTree(scene.brain);
    CHECK(exited.actor == pawn.Value() && exited.ai == ai.Value());
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
}

// 필수 문맥 data가 없으면 실패한다.
TEST(BtRunStateTree_MissingContext) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    RunScene scene(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(scene.ready && scene.AddRun() != nullptr && scene.Start());
    CHECK(scene.Reaches("Other") && scene.Count(TestCall::EnterState) == 0);
    CHECK(logs.Count(LogLevel::Error, MissingContextError) == 1);
}

// tree의 노드가 일하는 중에 멈추면 그 일이 끝날 때 나간다.
TEST(BtRunStateTree_StopWhileANodeWorks) {
    RunScene scene;
    REQUIRE(scene.ready && scene.AddRun() != nullptr);
    StateTreeWeakExecutionContext weak;
    ActionAt action(TestCall::EnterState, [&](StateTreeExecutionContext& context) noexcept {
        weak = context.MakeWeakExecutionContext();
    });
    scene.task->callback = &action;
    REQUIRE(scene.Start() && scene.Reaches("Run") && weak.IsValid());
    CHECK(weak.Run([&](StateTreeExecutionContext&) noexcept {
        scene.world.StopTree(scene.brain);
        CHECK(scene.Count(TestCall::ExitState) == 0);
    }));
    CHECK(scene.Count(TestCall::ExitState) == 1 && !weak.IsValid());
    REQUIRE(scene.Restart() && scene.Reaches("Run"));
    CHECK(scene.Count(TestCall::EnterState) == 2);
    // action이 scene보다 먼저 사라지므로 그 전에 나간다.
    scene.world.StopTree(scene.brain);
}

// tree의 노드가 자기 task를 끝내면 그 갱신이 끝날 때 나가고, task의 결과는 노드가 정한 것이다.
TEST(BtRunStateTree_FinishedByItsNode) {
    for (const TestCall at : {TestCall::EnterState, TestCall::Tick}) {
        for (const BtNodeResult result : {BtNodeResult::Succeeded, BtNodeResult::Failed}) {
            RunScene scene;
            REQUIRE(scene.ready && scene.AddRun() != nullptr);
            ActionAt action(at, [&](StateTreeExecutionContext&) noexcept {
                CHECK(scene.world.On(scene.brain, [&](BehaviorTreeComponent& value) noexcept {
                    const BtRuntimeTask* run = nullptr;
                    value.ForEachChildTask([&](const BtRuntimeTask& task, int32) noexcept {
                        run = task.NodeName() == "Run" ? &task : run;
                    });
                    CHECK(run != nullptr);
                    if (run != nullptr) {
                        value.OnTaskFinished(*run, result);
                    }
                }));
                CHECK(scene.Count(TestCall::ExitState) == 0);
            });
            scene.task->callback = &action;
            REQUIRE(scene.Start());
            CHECK(scene.Reaches(result == BtNodeResult::Succeeded ? StringView("Next")
                                                                  : StringView("Other")));
            CHECK(action.Done() && scene.Count(TestCall::EnterState) == 1);
            CHECK(scene.Count(TestCall::ExitState) == 1);
        }
    }
}

// 되풀이하는 behavior tree는 같은 실행 객체로 tree를 처음부터 다시 돌린다.
TEST(BtRunStateTree_RunsAgain) {
    constexpr uint32 Runs = 3;
    RunScene scene;
    REQUIRE(scene.ready && scene.AddRun() != nullptr);
    scene.task->tickResult = Status::Succeeded;
    REQUIRE(scene.Start(BtExecutionMode::Looped));
    scene.behavior.control.For("Next").finishOnTick = true;
    CHECK(
        scene.world.RunUntil([&]() noexcept { return scene.Count(TestCall::ExitState) == Runs; }));
    CHECK(scene.Count(TestCall::EnterState) == Runs);
}

// 도는 동안 필수 문맥 data가 없어지면 알리고 실패한다. 마지막 Pawn으로 나간다.
TEST(BtRunStateTree_LosesContext) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    RunScene scene(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(scene.ready && scene.AddRun() != nullptr && scene.world.Start());
    World& world = scene.world.Current();
    auto pawn = world.SpawnActor<Pawn>();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(pawn && ai);
    REQUIRE(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
        value.SetStopAiLogicOnUnpossess(false);
        CHECK(value.Possess(pawn.Value()));
    }));
    REQUIRE(scene.Start(ai.Value()) && scene.Reaches("Run"));
    REQUIRE(
        world.With<Controller>(ai.Value(), [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(scene.Reaches("Other") && scene.Count(TestCall::ExitState) == 1);
    CHECK(logs.Count(LogLevel::Warning, LostContextWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
}

// 약한 문맥으로 끝낸 task의 결과는 다음 Tick에 behavior tree로 간다.
TEST(BtRunStateTree_FinishFromOutside) {
    RunScene scene;
    REQUIRE(scene.ready && scene.AddRun() != nullptr);
    StateTreeWeakExecutionContext weak;
    ActionAt action(TestCall::EnterState, [&](StateTreeExecutionContext& context) noexcept {
        weak = context.MakeWeakExecutionContext();
    });
    scene.task->callback = &action;
    REQUIRE(scene.Start() && scene.Reaches("Run"));
    CHECK(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
    CHECK(scene.Reaches("Next") && !weak.IsValid());
}

} // namespace bt_run_state_tree_tests_file

} // namespace rocks::test
