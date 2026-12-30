#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 4.14절, SR1b): 노드 콜백 안에서 부른 Stop은
// 미뤄져 Start·Tick 끝에서 처리되고, Stop 안(나가기 콜백)에서 부른 Stop은 무시된다. 갱신 중
// Start·Tick은 Error 뒤 Failed다(UE DeferredStop_*).
namespace rocks::test {

namespace state_tree_exec_deferred_stop_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::ProbeStopPoint;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Status = StateTreeRunStatus;

// 들어가기·나가기 기록만 본다.
constexpr uint32 EnterExit = Calls(TestCall::EnterState, TestCall::ExitState);

// 전역 task GT와 Root[A, B](task RT·AT·BT), A의 OnTick 전환(B로 — 꺼 둠) 트리다.
struct DeferredTree {
    explicit DeferredTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        a = exec.Child(root, "A");
        b = exec.Child(root, "B");
        gt = exec.Task(ObjectHandle{}, "GT");
        rt = exec.Task(root, "RT");
        at = exec.Task(a, "AT");
        bt = exec.Task(b, "BT");
        toB = exec.Goto(a, StateTreeTransitionTrigger::OnTick, b);
        if (StateTreeTransition* transition = exec.Get<StateTreeTransition>(toB)) {
            transition->transitionEnabled = false;
        }
    }

    bool Ready() const noexcept {
        return exec.scene.registered && !b.IsNull() && !gt.IsNull() && !rt.IsNull() &&
               !at.IsNull() && !bt.IsNull() && !toB.IsNull();
    }

    ProbeTask* Task(ObjectHandle task) noexcept {
        return exec.Get<ProbeTask>(task);
    }

    // task가 point에서 Stop(status)를 부르게 한다.
    void StopIn(ObjectHandle task, ProbeStopPoint point, Status status = Status::Stopped) noexcept {
        Task(task)->stopIn = point;
        Task(task)->stopStatus = status;
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle gt;
    ObjectHandle rt;
    ObjectHandle at;
    ObjectHandle bt;
    ObjectHandle toB;
};

// 시작 기록(전역 → Root → A)이다.
constexpr const char* StartCalls = "GT.Enter+ RT.Enter+ AT.Enter+";

// 멈춤 기록(A → Root → 전역)이다.
constexpr const char* StopCalls = "AT.Exit+ RT.Exit+ GT.Exit+";

} // namespace

TEST(StateTreeExec_DeferredStop_DuringStart) {
    // 전역 task·상태 task EnterState에서 부른 Stop: Start는 끝까지 들어간 뒤 그 status로 멈춘다.
    struct Case {
        bool global;
        Status status;
    };

    const Case cases[] = {{true, Status::Stopped},
                          {false, Status::Stopped},
                          {false, Status::Failed},
                          {true, Status::Succeeded}};
    uint64 id = 120;
    for (const Case& item : cases) {
        state_tree_test::TreeLogs logs;
        LogInstallScope installed(logs.logs);
        DeferredTree tree(id++);
        REQUIRE(tree.Ready());
        tree.StopIn(item.global ? tree.gt : tree.at, ProbeStopPoint::EnterState, item.status);
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            CHECK(run.context.Start() == item.status);
            CHECK(CallsAre(tree.exec.log,
                           "GT.Enter+ RT.Enter+ AT.Enter+ AT.Exit+ RT.Exit+ GT.Exit+", EnterExit));
            CHECK(tree.exec.log.Find("AT", TestCall::ExitState).status == item.status);
            CHECK(run.context.RunStatus() == Status::Unset);
            CHECK(run.context.ActiveStates().Num() == 0);

            // 미룬 Stop은 처리 뒤 남지 않는다 — 다시 시작해도 같은 길이다.
            tree.exec.log.Clear();
            CHECK(run.context.Start() == item.status);
            CHECK(CallsAre(tree.exec.log,
                           "GT.Enter+ RT.Enter+ AT.Enter+ AT.Exit+ RT.Exit+ GT.Exit+", EnterExit));
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_DeferredStop_DuringTick) {
    // 전역 task·상태 task Tick, 상태 완료, task TriggerTransitions에서 부른 Stop은 Tick 끝에서
    // 처리된다. Tick 안의 나머지 task tick은 그대로 하고 전환 판정은 건너뛴다.
    struct Case {
        bool global;
        ProbeStopPoint point;
        const char* calls;
    };

    const Case cases[] = {
        {true, ProbeStopPoint::Tick, "GT.Tick RT.Tick AT.Tick AT.Exit+ RT.Exit+ GT.Exit+"},
        {false, ProbeStopPoint::Tick, "GT.Tick RT.Tick AT.Tick AT.Exit+ RT.Exit+ GT.Exit+"},
        {false, ProbeStopPoint::StateCompleted,
         "GT.Tick RT.Tick AT.Tick AT.Completed RT.Completed AT.Exit+ RT.Exit+ GT.Exit+"},
        {false, ProbeStopPoint::TriggerTransitions,
         "GT.Tick RT.Tick AT.Tick AT.Trigger AT.Exit+ RT.Exit+ GT.Exit+"},
    };
    uint64 id = 130;
    for (const Case& item : cases) {
        state_tree_test::TreeLogs logs;
        LogInstallScope installed(logs.logs);
        DeferredTree tree(id++);
        REQUIRE(tree.Ready());
        tree.StopIn(item.global ? tree.gt : tree.at, item.point, Status::Failed);
        if (item.point == ProbeStopPoint::StateCompleted) {
            tree.Task(tree.at)->tickResult = Status::Succeeded;
        }

        tree.Task(tree.at)->shouldAffectTransitions =
            item.point == ProbeStopPoint::TriggerTransitions;
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            CHECK(CallsAre(tree.exec.log, StartCalls));
            tree.exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Failed);
            CHECK(CallsAre(tree.exec.log, item.calls));
            CHECK(tree.exec.log.Find("RT", TestCall::ExitState).status == Status::Failed);
            CHECK(run.context.RunStatus() == Status::Unset);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_DeferredStop_DuringExit) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // Stop 안의 나가기 콜백이 부른 Stop은 무시된다(전역·상태 task 모두).
    for (const bool global : {true, false}) {
        DeferredTree tree(global ? 140 : 141);
        REQUIRE(tree.Ready());
        tree.StopIn(global ? tree.gt : tree.at, ProbeStopPoint::ExitState, Status::Failed);
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            tree.exec.log.Clear();
            CHECK(run.context.Stop() == Status::Stopped);
            CHECK(CallsAre(tree.exec.log, StopCalls));
            CHECK(run.context.RunStatus() == Status::Unset);

            // 무시된 Stop은 남지 않는다 — 다음 시작이 보통으로 돈다.
            tree.exec.log.Clear();
            CHECK(run.context.Start() == Status::Running);
            CHECK(CallsAre(tree.exec.log, StartCalls));
            CHECK(run.context.Tick(0.1f) == Status::Running);
        }

        CHECK(allocator.live == 0);
    }

    // 전환의 나가기 콜백이 부른 Stop은 Tick 끝에서 처리된다(B에 들어간 뒤 멈춤).
    DeferredTree tree(142);
    REQUIRE(tree.Ready());
    tree.StopIn(tree.at, ProbeStopPoint::ExitState);
    tree.exec.Get<StateTreeTransition>(tree.toB)->transitionEnabled = true;
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        tree.exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Stopped);
        CHECK(CallsAre(tree.exec.log, "AT.Exit+ BT.Enter+ BT.Exit+ RT.Exit+ GT.Exit+", EnterExit));
        CHECK(tree.exec.log.Find("BT", TestCall::ExitState).status == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_DeferredStop_ReentrantStartTick) {
    // 노드 콜백 안의 Start·Tick은 Error 뒤 Failed이고 실행은 그대로 이어진다(SRD29).
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    DeferredTree tree(150);
    REQUIRE(tree.Ready());
    tree.Task(tree.at)->restartIn = ProbeStopPoint::Tick;
    tree.Task(tree.bt)->restartIn = ProbeStopPoint::EnterState;
    tree.exec.Get<StateTreeTransition>(tree.toB)->transitionEnabled = true;
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        tree.exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(tree.exec.log, "GT.Tick RT.Tick AT.Tick AT.ReStart AT.ReTick AT.Exit+ "
                                      "BT.Enter+ BT.ReStart BT.ReTick"));
        CHECK(tree.exec.log.Find("AT", TestCall::ReentrantStart).status == Status::Failed);
        CHECK(tree.exec.log.Find("AT", TestCall::ReentrantTick).status == Status::Failed);
        CHECK(tree.exec.log.Find("BT", TestCall::ReentrantStart).status == Status::Failed);
        CHECK(tree.exec.log.Find("BT", TestCall::ReentrantTick).status == Status::Failed);
        CHECK(run.ActiveIs("Root.B"));
        CHECK(logs.Count(LogLevel::Error,
                         "State Tree ({Asset}) can't be started while it is updating") == 2);
        CHECK(logs.Count(LogLevel::Error,
                         "State Tree ({Asset}) can't be ticked while it is updating") == 2);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_exec_deferred_stop_tests_file

} // namespace rocks::test
