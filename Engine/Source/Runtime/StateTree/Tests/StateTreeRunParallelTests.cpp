#include "StateTreeRunParallelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <StateTree/Tasks/StateTreeDelayTask.generated.h>
#include <StateTree/Tasks/StateTreeDelayTask.h>

// 나란히 도는 tree의 실행 시험이다(Docs/Design/StateTree 11.17절, SR5c2): 드나들기, 끝남, event와
// 전환 차례, 되부르기, 깨우기. UE StateTreeRunParallelStateTreeTaskTest의 것을 옮겼다.
namespace rocks::test {

namespace state_tree_run_parallel_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using Priority = StateTreeTransitionPriority;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* NoTreeError =
    "State Tree ({Asset}) node ({Node}) can't run a parallel tree: no state tree is set";
constexpr const char* NoTemplateError =
    "State Tree ({Asset}) node ({Node}) can't run its parallel tree: no template was added for it";
constexpr const char* RunningError =
    "State Tree ({Asset}) node ({Node}) can't run parallel tree '{Target}': it is already running";
constexpr const char* NoTreeWarning =
    "State Tree ({Asset}) node ({Node}) has no state tree and no tag to override it, it always "
    "fails";
constexpr uint64 Seed = 4242;
constexpr uint32 SeedHalfBits = 32;
constexpr float WaitSeconds = 2.0f;

// 나란히 도는 tree를 뿌리의 끝남 전환으로 result로 끝낸다.
bool FinishTree(ParallelTree& tree, Status result) noexcept {
    tree.Use(tree.asset);
    tree.Get<ProbeTask>(tree.ft)->tickResult = result;
    const bool succeeded = result == Status::Succeeded;
    const bool linked =
        !tree.Link(tree.fightState, succeeded ? Trigger::OnStateSucceeded : Trigger::OnStateFailed,
                   succeeded ? StateTreeTransitionType::Succeeded : StateTreeTransitionType::Failed)
             .IsNull();
    tree.Use(tree.host);
    return linked;
}

} // namespace

// 자식 상태와 함께 돌고, 상태를 나가면 멈춘다. 다시 들어가면 새로 시작한다.
TEST(StateTreeRunParallel_Basic) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    tree.Use(tree.asset);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    tree.Use(tree.host);
    const ObjectHandle other = tree.Root("Other");
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, other).IsNull());
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(other, Trigger::OnTick, tree.root).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.A"));
    CHECK(CallsAre(tree.log, "FT.Enter+ XT.Enter+ RT.Enter+ AT.Enter+", EnterExitGlobals));
    tree.log.Clear();
    CHECK(run.Ticks("Root.B"));
    CHECK(tree.log.Count("FT", TestCall::Tick) == 1 && tree.log.Count("XT", TestCall::Tick) == 1);
    CHECK(tree.log.Count("YT", TestCall::EnterState) == 1);
    tree.log.Clear();
    CHECK(run.Ticks("Other"));
    CHECK(CallsAre(tree.log, "BT.Exit+ RT.Exit+ YT.Exit+ FT.Exit+", EnterExitGlobals));
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.log.Count("XT", TestCall::EnterState) == 1);
    CHECK(run.Stops() && tree.log.Count("XT", TestCall::ExitState) == 1);
}

// 나란히 도는 tree가 끝나면 task가 같은 결과로 끝난다. 시작하자마자 끝나도 같다.
TEST(StateTreeRunParallel_Finishes) {
    for (const Status result : {Status::Succeeded, Status::Failed}) {
        for (const bool atStart : {false, true}) {
            ParallelTree tree;
            REQUIRE(tree.ready && tree.LeaveOnCompletion());
            if (atStart) {
                tree.Use(tree.asset);
                const ObjectHandle global = tree.Task(ObjectHandle{}, "AG");
                REQUIRE(!global.IsNull());
                tree.Get<ProbeTask>(global)->enterResult = result;
                tree.Use(tree.host);
            } else {
                REQUIRE(FinishTree(tree, result));
            }

            AssetRun run(tree);
            REQUIRE(run.started);
            CHECK(run.Ticks(result == Status::Succeeded ? "Done" : "Lost"));
            CHECK(run.Stops() && Balanced(tree.log));
        }
    }
}

// 나란히 도는 tree의 노드가 Stop을 부르면 그 tree만 멈추고 task도 멈춤으로 끝난다.
TEST(StateTreeRunParallel_StopInside) {
    ParallelTree tree;
    REQUIRE(tree.ready && !tree.Goto(tree.root, Trigger::OnStateCompleted, tree.done).IsNull());
    tree.Get<ProbeTask>(tree.xt)->stopIn = state_tree_fixture::ProbeStopPoint::Tick;
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Done"));
    CHECK(tree.log.Count("XT", TestCall::ExitState) == 1);
    CHECK(run.Stops() && Balanced(tree.log));
}

// 모두 끝나야 하는 상태에서 먼저 끝난 tree는 자기 결과를 지키며 기다린다(UE Completion).
TEST(StateTreeRunParallel_CompletesAll) {
    ParallelTree tree;
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    const ObjectHandle bow = tree.Root("Bow");
    const ObjectHandle bw = tree.Task(bow, "BW");
    REQUIRE(!bw.IsNull());
    tree.Get<ProbeTask>(bw)->tickResult = Status::Succeeded;
    tree.Get<ProbeTask>(bw)->ticksBeforeResult = 1;
    REQUIRE(
        !tree.Link(bow, Trigger::OnStateSucceeded, StateTreeTransitionType::Succeeded).IsNull());
    tree.Use(tree.host);
    REQUIRE(tree.ready && FinishTree(tree, Status::Succeeded) && tree.LeaveOnCompletion());
    REQUIRE(!AddParallel(tree, tree.root, "P2", tree.third).IsNull());
    tree.Get<StateTreeState>(tree.root)->tasksCompletion = StateTreeTaskCompletionType::All;
    tree.Get<ProbeTask>(tree.rt)->tickResult = Status::Succeeded;
    AssetRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.log.Count("FT", TestCall::ExitState) == 1);
    CHECK(tree.log.Count("BW", TestCall::ExitState) == 0);
    tree.log.Clear();
    CHECK(run.Ticks("Done"));
    CHECK(tree.log.Count("FT", TestCall::Tick) == 0);
    CHECK(tree.log.Count("BW", TestCall::ExitState) == 1);
    CHECK(run.Stops());
}

// 부를 것이 없으면 실패다(UE InvalidStateTreeReference).
TEST(StateTreeRunParallel_CannotFind) {
    for (const bool hasAsset : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ParallelTree tree;
        REQUIRE(tree.ready && tree.LeaveOnCompletion());
        const ObjectHandle second = AddParallel(tree, tree.root, "P2", ObjectHandle{});
        REQUIRE(!second.IsNull());
        tree.Get<ParallelTask>(hasAsset ? second : tree.p)->taskEnabled = false;
        const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
        ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
        CHECK(logs.Count(LogLevel::Warning, NoTreeWarning) == 1);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        CHECK(run.context.Tick(Step) == Status::Running && run.ActiveIs("Lost"));
        CHECK(logs.Count(LogLevel::Error, hasAsset ? NoTemplateError : NoTreeError) == 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 서로를 나란히 부르는 에셋은 두 번째에서 멈춘다. 상태·전역 task·LinkedAsset을 거친 것 모두다.
TEST(StateTreeRunParallel_Recursion) {
    enum class Case : uint8 {
        State,
        Global,
        ThroughLinked
    };

    for (const Case item : {Case::State, Case::Global, Case::ThroughLinked}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ParallelTree tree;
        REQUIRE(tree.ready);
        if (item == Case::ThroughLinked) {
            // host의 상태가 asset을 부르고 asset의 전역 task가 host를 나란히 부른다. 고르는 동안
            // 시작하므로 부른 상태는 아직 활성이 아니다.
            tree.Get<ParallelTask>(tree.p)->taskEnabled = false;
            REQUIRE(!tree.CallAsset(tree.a, "Call", tree.asset).IsNull());
        }

        tree.Use(tree.asset);
        const ObjectHandle parent = item == Case::State ? tree.fightState : ObjectHandle{};
        REQUIRE(!AddParallel(tree, parent, "Back", tree.host).IsNull());
        tree.Use(tree.host);
        const AssetTemplates templates(tree);
        REQUIRE(templates.ready);
        AssetRun run(templates, tree, tree.scene.env.allocator);
        REQUIRE(run.data.AddLinkedTemplate(templates.host));
        static_cast<void>(run.context.Start());
        CHECK(logs.Count(LogLevel::Error, RunningError) == 1);
        static_cast<void>(run.context.Stop());
        CHECK(Balanced(tree.log));
    }
}

// 같은 에셋을 나란히 두 번 돌리는 것은 된다. 저마다 자기 상태를 가진다.
TEST(StateTreeRunParallel_SameAssetTwice) {
    ParallelTree tree;
    REQUIRE(tree.ready && !AddParallel(tree, tree.a, "P2", tree.asset).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.A"));
    CHECK(tree.log.Count("XT", TestCall::EnterState) == 2);
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Stops() && Balanced(tree.log));
}

// 두 tree가 같은 event를 기다리면 우선순위가 높은 쪽, 같으면 잎 쪽이 가져간다(UE
// ParallelEventPriority).
TEST(StateTreeRunParallel_EventPriority) {
    for (const Priority priority : {Priority::Low, Priority::Normal, Priority::High}) {
        ParallelTree tree;
        REQUIRE(tree.ready);
        tree.Get<ParallelTask>(tree.p)->transitionHandlingPriority = priority;
        const StateTreeEventDesc desc = state_tree_event_test::EventDesc(tree.mode);
        REQUIRE(!state_tree_event_test::OnEvent(tree, tree.a, tree.b, desc).IsNull());
        tree.Use(tree.asset);
        REQUIRE(!state_tree_event_test::OnEvent(tree, tree.x, tree.y, desc).IsNull());
        tree.Use(tree.host);
        AssetRun run(tree);
        REQUIRE(run.started);
        REQUIRE(run.context.SendEvent(state_tree_event_test::TagOf(tree.mode)));
        const bool parallelFirst = priority == Priority::High;
        CHECK(run.Ticks(parallelFirst ? "Root.A" : "Root.B"));
        CHECK(tree.log.Count("YT", TestCall::EnterState) == (parallelFirst ? 1u : 0u));
        CHECK(!run.data.Events().HasEvents());
        CHECK(run.Stops());
    }
}

// 나란히 도는 tree가 판정 안에서 보낸 event는 다음 판정까지 남아 다른 tree도 본다(UE
// ParallelTreeSendEvents).
TEST(StateTreeRunParallel_SendEvents) {
    // host: Root[P → asset, P2 → third]. asset: Fight{X →(Tick)→ Y[보냄 mode]}, event other면 Z로.
    // third: Bow{I →(mode)→ J[보냄 other]}.
    ParallelTree tree;
    SendOnCall sendMode(tree.mode);
    SendOnCall sendOther(tree.other);
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    const ObjectHandle bow = tree.Root("Bow");
    const ObjectHandle i = tree.Child(bow, "I");
    const ObjectHandle j = tree.Child(bow, "J");
    const ObjectHandle jt = tree.Task(j, "JT");
    REQUIRE(!tree.Task(i, "IT").IsNull() && !jt.IsNull());
    tree.Get<ProbeTask>(jt)->callback = &sendOther;
    REQUIRE(!state_tree_event_test::OnEvent(tree, i, j, state_tree_event_test::EventDesc(tree.mode))
                 .IsNull());
    tree.Use(tree.asset);
    const ObjectHandle z = tree.Child(tree.fightState, "Z");
    REQUIRE(!tree.Task(z, "ZT").IsNull());
    tree.Get<ProbeTask>(tree.yt)->callback = &sendMode;
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    REQUIRE(!state_tree_event_test::OnEvent(tree, tree.fightState, z,
                                            state_tree_event_test::EventDesc(tree.other),
                                            Priority::Critical)
                 .IsNull());
    tree.Use(tree.host);
    REQUIRE(tree.ready && !AddParallel(tree, tree.root, "P2", tree.third).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started && !run.data.Events().HasEvents());

    // 뒤의 task가 먼저 판정하므로 third는 다음 Tick에 본다.
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.log.Count("YT", TestCall::EnterState) == 1);
    CHECK(tree.log.Count("JT", TestCall::EnterState) == 0);
    CHECK(run.data.Events().Size() == 1);

    // third가 보낸 것은 뒤에 판정하는 asset이 같은 Tick에 본다.
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.log.Count("JT", TestCall::EnterState) == 1);
    CHECK(tree.log.Count("ZT", TestCall::EnterState) == 1);
    CHECK(!run.data.Events().HasEvents());
    CHECK(run.Stops());
}

// 아무도 쓰지 않은 event는 한 판정만 더 산다.
TEST(StateTreeRunParallel_UnusedEventExpires) {
    ParallelTree tree;
    SendOnCall send(tree.mode);
    tree.Get<ProbeTask>(tree.yt)->callback = &send;
    tree.Use(tree.asset);
    REQUIRE(tree.ready && !tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    tree.Use(tree.host);
    AssetRun run(tree);
    REQUIRE(run.started && run.Ticks("Root.A"));
    CHECK(run.data.Events().Size() == 1);
    CHECK(run.Ticks("Root.A"));
    CHECK(!run.data.Events().HasEvents());
    CHECK(run.Stops());
}

// 나란히 도는 tree의 난수는 부모의 난수에서 갈라진다.
TEST(StateTreeRunParallel_Seed) {
    ParallelTree tree;
    Keeper first;
    Keeper second;
    tree.Get<ProbeTask>(tree.xt)->callback = &first;
    tree.Get<ProbeTask>(tree.at)->callback = &second;
    REQUIRE(tree.ready);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    StateTreeStartParameters parameters;
    parameters.randomSeed = Seed;
    REQUIRE(run.ready && run.context.Start(parameters) == Status::Running);
    RandomStream expected(Seed);
    const uint64 high = expected.NextUInt32();
    const uint64 seed = (high << SeedHalfBits) | expected.NextUInt32();
    CHECK(first.random == RandomStream(seed).GetState());
    CHECK(second.random == expected.GetState());
    CHECK(run.Stops());
}

// 부모는 나란히 도는 tree가 깰 때까지 잔다.
TEST(StateTreeRunParallel_Sleeps) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    tree.Sleepy();
    tree.Use(tree.asset);
    const ObjectHandle delay = tree.scene.Node<StateTreeDelayTask>(tree.asset, "D");
    REQUIRE(!delay.IsNull() && tree.scene.AddTask(tree.x, delay));
    tree.Get<StateTreeDelayTask>(delay)->instance.duration = WaitSeconds;
    REQUIRE(!tree.Goto(tree.x, Trigger::OnStateSucceeded, tree.y).IsNull());
    tree.Use(tree.host);
    AssetRun run(tree);
    REQUIRE(run.started);
    const auto next = [&]() noexcept { return run.context.NextScheduledTick(); };
    CHECK(next().IsAfter() && next().Seconds() == WaitSeconds);
    CHECK(run.context.Tick(0.5f) == Status::Running);
    CHECK(next().IsAfter() && next().Seconds() == WaitSeconds - 0.5f);
    CHECK(run.context.Tick(WaitSeconds) == Status::Running);
    CHECK(tree.log.Count("YT", TestCall::EnterState) == 1);
    CHECK(next().IsSleep());
    CHECK(run.Stops());
}

// 아무도 쓰지 않은 event는 한 번만 깨운다. 나란히 도는 tree가 다른 event를 기다려도 같다.
TEST(StateTreeRunParallel_SleepsAfterUnusedEvent) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    tree.Sleepy();
    tree.Use(tree.asset);
    tree.Get<ProbeTask>(tree.xt)->shouldCallTickOnlyOnEvents = true;
    REQUIRE(!state_tree_event_test::OnEvent(tree, tree.x, tree.y,
                                            state_tree_event_test::EventDesc(tree.other))
                 .IsNull());
    tree.Use(tree.host);
    AssetRun run(tree);
    REQUIRE(run.started && run.context.NextScheduledTick().IsSleep());
    REQUIRE(run.context.SendEvent(state_tree_event_test::TagOf(tree.mode)));
    CHECK(run.context.NextScheduledTick().IsNextFrame());
    CHECK(run.Ticks("Root.A"));
    CHECK(!run.data.Events().HasEvents());
    CHECK(run.context.NextScheduledTick().IsSleep());
    CHECK(run.Stops());
}

// 갱신 밖에서 나란히 도는 tree에 일이 생기면 부모가 깬다.
TEST(StateTreeRunParallel_Wakes) {
    enum class Case : uint8 {
        Event,
        Finish,
        Request
    };

    for (const Case item : {Case::Event, Case::Finish, Case::Request}) {
        ParallelTree tree;
        Keeper keeper;
        tree.Get<ProbeTask>(tree.xt)->callback = &keeper;
        REQUIRE(tree.ready);
        tree.Sleepy();
        AssetRun run(tree);
        REQUIRE(run.started && run.context.NextScheduledTick().IsSleep());
        WakeCounter wakes;
        run.data.SetTickScheduler(&wakes);
        switch (item) {
        case Case::Event:
            CHECK(keeper.weak.SendEvent(state_tree_event_test::TagOf(tree.mode)));
            // 대기열은 부모의 것이다.
            CHECK(run.data.Events().Size() == 1);
            break;
        case Case::Finish:
            CHECK(keeper.weak.FinishTask(StateTreeFinishTaskType::Succeeded));
            break;
        case Case::Request:
            CHECK(keeper.weak.RequestTransition(StateTreeStateHandle{}));
            break;
        }

        CHECK(wakes.count == 1);
        CHECK(run.context.NextScheduledTick().IsNextFrame());
        CHECK(run.Stops());
        CHECK(!keeper.weak.IsValid());
    }
}

// 부모를 멈추지 않고 비우면 나란히 도는 tree도 나가기 없이 사라진다.
TEST(StateTreeRunParallel_ParentReset) {
    ParallelTree tree;
    Keeper keeper;
    tree.Get<ProbeTask>(tree.xt)->callback = &keeper;
    REQUIRE(tree.ready);
    TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        AssetRun run(AssetTemplates(tree), tree, allocator);
        REQUIRE(run.Starts());
        REQUIRE(run.context.SendEvent(state_tree_event_test::TagOf(tree.mode)));
        tree.log.Clear();
        run.data.Reset();
        CHECK(tree.log.Size() == 0);
        CHECK(!keeper.weak.IsValid());
    }

    keeper.weak = StateTreeWeakExecutionContext();
    CHECK(allocator.live == 0);
}

// 어느 할당이 실패해도 새지 않고 짝이 맞는다. override로 부르는 길도 같다.
TEST(StateTreeRunParallel_AllocationFailures) {
    constexpr uint64 MaxAttempts = 1000;
    for (const bool overridden : {false, true}) {
        ParallelTree tree;
        REQUIRE(tree.ready);
        tree.Get<ParallelTask>(tree.p)->stateTreeOverrideTag.id = tree.fight;
        const AssetTemplates templates(tree);
        REQUIRE(templates.ready);
        StateTreeLinkedOverride entry;
        entry.stateTag.id = tree.fight;
        entry.asset = tree.asset;
        bool finished = false;
        for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
            TreeLiveAllocator allocator(tree.scene.env.allocator);
            {
                AssetRun run(templates, tree, allocator);
                REQUIRE(run.ready);
                REQUIRE(!overridden ||
                        run.data.SetLinkedOverrides(tree.scene.registry.Types(), {&entry, 1}));
                tree.log.Clear();
                allocator.FailOnce(attempt);
                static_cast<void>(run.context.Start());
                static_cast<void>(run.context.Tick(Step));
                static_cast<void>(run.context.Stop());
                finished = allocator.attempts < attempt;
                CHECK(Balanced(tree.log));
            }

            CHECK(allocator.live == 0);
        }

        CHECK(finished);
    }
}

} // namespace state_tree_run_parallel_tests_file

} // namespace rocks::test
