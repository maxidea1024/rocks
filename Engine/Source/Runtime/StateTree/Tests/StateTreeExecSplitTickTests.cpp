#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 5.7절, SR1c): 나눠 부르는 Tick — TickUpdateTasks는
// task tick·완료만, TickTriggerTransitions는 전환만, 둘을 이어 부른 결과는 Tick 한 번과 같고 각
// postlude가 미룬 Stop을 처리한다(UE RunParallel task의 TickUpdateTasks·TickTriggerTransitions).
namespace rocks::test {

namespace state_tree_exec_split_tick_tests_file {

namespace {

using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeStopPoint;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using state_tree_fixture::TestCallLog;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* UpdatingTickError =
    "State Tree ({Asset}) can't be ticked while it is updating";

// Root{A[GT 전역, AT], Done[DT]}이고 A가 성공하면 Done이다. AT는 두 번째 tick에 성공한다.
struct SplitTree {
    explicit SplitTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        a = exec.Child(root, "A");
        done = exec.Child(root, "Done");
        global = exec.Task(ObjectHandle{}, "GT");
        aTask = exec.Task(a, "AT");
        ready = exec.scene.registered && !global.IsNull() && !aTask.IsNull() &&
                !exec.Task(done, "DT").IsNull() &&
                !exec.Goto(a, Trigger::OnStateSucceeded, done).IsNull();
        if (ready) {
            exec.Get<ProbeTask>(aTask)->tickResult = Status::Succeeded;
            exec.Get<ProbeTask>(aTask)->ticksBeforeResult = 1;
        }
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle done;
    ObjectHandle global;
    ObjectHandle aTask;
    bool ready = false;
};

// 두 기록의 노드·호출·변화 종류·상태 값이 차례로 같은지다.
bool SameCalls(const TestCallLog& left, const TestCallLog& right) noexcept {
    if (left.Size() != right.Size() || left.Overflowed() || right.Overflowed()) {
        return false;
    }

    for (uint32 index = 0; index < left.Size(); ++index) {
        const state_tree_fixture::TestCallRecord& one = left[index];
        const state_tree_fixture::TestCallRecord& two = right[index];
        if (StringView(one.node) != StringView(two.node) || one.call != two.call ||
            one.changeType != two.changeType || one.state != two.state ||
            one.status != two.status || one.value != two.value) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(StateTreeExec_SplitTick_Halves) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    SplitTree tree(940);
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);

        // TickTriggerTransitions만 되풀이하면 task tick이 없다.
        tree.exec.log.Clear();
        for (uint32 call = 0; call < 3; ++call) {
            CHECK(run.context.TickTriggerTransitions() == Status::Running);
        }

        CHECK(tree.exec.log.CountCalls(TestCall::Tick) == 0);
        CHECK(run.ActiveIs("Root.A"));

        // TickUpdateTasks는 task를 tick하고 완료를 알리지만 전환하지 않는다.
        CHECK(run.context.TickUpdateTasks(0.1f) == Status::Running);
        CHECK(run.context.TickUpdateTasks(0.1f) == Status::Running);
        CHECK(tree.exec.log.Count("AT", TestCall::Tick) == 2);
        CHECK(tree.exec.log.Count("AT", TestCall::StateCompleted) == 1);
        CHECK(run.context.LastTickStatus() == Status::Succeeded);
        CHECK(run.ActiveIs("Root.A"));

        // 이어서 TickTriggerTransitions가 앞 갱신의 완료로 전환한다.
        CHECK(run.context.TickTriggerTransitions() == Status::Running);
        CHECK(run.ActiveIs("Root.Done"));
        CHECK(tree.exec.log.Count("AT", TestCall::ExitState) == 1);
        static_cast<void>(run.context.Stop());
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_SplitTick_SameAsTick) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 같은 트리 둘을 하나는 Tick, 하나는 TickUpdateTasks·TickTriggerTransitions로 돌린다.
    SplitTree whole(941);
    SplitTree split(943);
    REQUIRE(whole.ready && split.ready);
    const SharedPtr<const StateTreeTemplate> wholeTempl = whole.exec.Build();
    const SharedPtr<const StateTreeTemplate> splitTempl = split.exec.Build();
    REQUIRE(wholeTempl.Get() != nullptr && splitTempl.Get() != nullptr);
    state_tree_test::TreeLiveAllocator wholeAllocator(whole.exec.scene.env.allocator);
    state_tree_test::TreeLiveAllocator splitAllocator(split.exec.scene.env.allocator);
    {
        ExecRun wholeRun(wholeTempl, wholeAllocator);
        ExecRun splitRun(splitTempl, splitAllocator);
        REQUIRE(wholeRun.ready && splitRun.ready);
        REQUIRE(wholeRun.context.Start() == Status::Running);
        REQUIRE(splitRun.context.Start() == Status::Running);
        for (uint32 tick = 0; tick < 4; ++tick) {
            const Status wholeStatus = wholeRun.context.Tick(0.1f);
            Status splitStatus = splitRun.context.TickUpdateTasks(0.1f);
            if (splitStatus == Status::Running) {
                splitStatus = splitRun.context.TickTriggerTransitions();
            }

            CHECK(wholeStatus == splitStatus);
        }

        CHECK(wholeRun.ActiveIs("Root.Done"));
        CHECK(splitRun.ActiveIs("Root.Done"));
        CHECK(SameCalls(whole.exec.log, split.exec.log));
        static_cast<void>(wholeRun.context.Stop());
        static_cast<void>(splitRun.context.Stop());
    }

    CHECK(wholeAllocator.live == 0 && splitAllocator.live == 0);
}

TEST(StateTreeExec_SplitTick_QueuedRequest) {
    // 바깥에서 넣은 요청은 TickTriggerTransitions 하나로 소비된다(task tick 없이).
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    SplitTree tree(942);
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        run.context.RequestTransition(StateNamed(*templ, "Done"));
        CHECK(run.ActiveIs("Root.A"));
        tree.exec.log.Clear();
        CHECK(run.context.TickTriggerTransitions() == Status::Running);
        CHECK(run.ActiveIs("Root.Done"));
        CHECK(tree.exec.log.CountCalls(TestCall::Tick) == 0);
        static_cast<void>(run.context.Stop());
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_SplitTick_DeferredStopAndStatus) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 각 함수 안 콜백의 Stop은 그 함수의 postlude에서 처리된다.
    for (const ProbeStopPoint point : {ProbeStopPoint::Tick, ProbeStopPoint::TriggerTransitions}) {
        SplitTree tree(point == ProbeStopPoint::Tick ? 950 : 951);
        REQUIRE(tree.ready);
        ProbeTask* task = tree.exec.Get<ProbeTask>(tree.aTask);
        task->stopIn = point;
        task->stopStatus = Status::Succeeded;
        task->shouldAffectTransitions = true;
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            if (point == ProbeStopPoint::Tick) {
                CHECK(run.context.TickUpdateTasks(0.1f) == Status::Succeeded);
            } else {
                CHECK(run.context.TickUpdateTasks(0.1f) == Status::Running);
                CHECK(run.context.TickTriggerTransitions() == Status::Succeeded);
            }

            CHECK(run.context.RunStatus() == Status::Unset);
            CHECK(tree.exec.log.Find("GT", TestCall::ExitState).status == Status::Succeeded);

            // Running이 아니면 그 실행 상태를 그대로 돌려준다(시작 전 Unset).
            CHECK(run.context.TickUpdateTasks(0.1f) == Status::Unset);
            CHECK(run.context.TickTriggerTransitions() == Status::Unset);
        }

        CHECK(allocator.live == 0);
    }

    // 콜백 안에서 부른 TickUpdateTasks·TickTriggerTransitions는 Error 뒤 Failed다.
    {
        SplitTree tree(952);
        REQUIRE(tree.ready);
        ProbeTask* task = tree.exec.Get<ProbeTask>(tree.aTask);
        task->restartIn = ProbeStopPoint::Tick;
        task->restartSplit = true;
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            CHECK(run.context.TickUpdateTasks(0.1f) == Status::Running);
            CHECK(tree.exec.log.Count("AT", TestCall::ReentrantTick) == 2);
            CHECK(tree.exec.log.Find("AT", TestCall::ReentrantTick, 0).status == Status::Failed);
            CHECK(tree.exec.log.Find("AT", TestCall::ReentrantTick, 1).status == Status::Failed);
            CHECK(logs.Count(LogLevel::Error, UpdatingTickError) == 2);
            CHECK(run.ActiveIs("Root.A"));
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
    }
}

} // namespace state_tree_exec_split_tick_tests_file

} // namespace rocks::test
