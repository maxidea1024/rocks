#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 4.14절, SR1b): 시작·멈춤 순서와 결과, 다시 시작,
// template 없음, 전역 task 결과로 끝나는 시작, 처음 선택·들어가기 실패, 자리가 template 기본값의
// 사본임, 할당 실패 뒤 들어간 것을 모두 나감.
namespace rocks::test {

namespace state_tree_exec_start_stop_tests_file {

namespace {

using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_exec_test::MakeAllocating;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// 0이 아닌 instance 기본값이다(자리가 기본값의 사본인지 본다).
constexpr int32 TaskDefaultValue = 40;
constexpr int32 EvaluatorDefaultValue = 7;

// evaluator EV·전역 task GT와 Root[A[A1]](task RT·AT·A1T) 트리다.
struct StartStopTree {
    explicit StartStopTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        a = exec.Child(root, "A");
        a1 = exec.Child(a, "A1");
        ev = exec.Evaluator("EV");
        gt = exec.Task(ObjectHandle{}, "GT");
        rt = exec.Task(root, "RT");
        at = exec.Task(a, "AT");
        a1t = exec.Task(a1, "A1T");
    }

    bool Ready() const noexcept {
        return exec.scene.registered && !a1.IsNull() && !ev.IsNull() && !gt.IsNull() &&
               !rt.IsNull() && !at.IsNull() && !a1t.IsNull();
    }

    ProbeTask* Task(ObjectHandle task) noexcept {
        return exec.Get<ProbeTask>(task);
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle a1;
    ObjectHandle ev;
    ObjectHandle gt;
    ObjectHandle rt;
    ObjectHandle at;
    ObjectHandle a1t;
};

// 들어가기·나가기 수가 노드마다 같은가(evaluator는 TreeStart·TreeStop).
bool Balanced(const state_tree_fixture::TestCallLog& log) noexcept {
    for (const StringView task :
         {StringView("GT"), StringView("RT"), StringView("AT"), StringView("A1T")}) {
        if (log.Count(task, TestCall::EnterState) != log.Count(task, TestCall::ExitState)) {
            return false;
        }
    }

    return log.Count("EV", TestCall::TreeStart) == log.Count("EV", TestCall::TreeStop);
}

} // namespace

TEST(StateTreeExec_StartStop_Order) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    StartStopTree tree(100);
    REQUIRE(tree.Ready());
    tree.Task(tree.at)->instance.value = TaskDefaultValue;
    tree.exec.Get<ProbeEvaluator>(tree.ev)->instance.value = EvaluatorDefaultValue;
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        CHECK(run.context.RunStatus() == Status::Unset);
        CHECK(run.context.LastTickStatus() == Status::Failed);
        CHECK(run.context.ActiveStates().Num() == 0);
        CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);

        // 시작: 전역(evaluator → 전역 task) → evaluator Tick(0) → 뿌리 → 잎, 모두 Changed.
        CHECK(run.context.Start() == Status::Running);
        CHECK(CallsAre(tree.exec.log,
                       "EV.TreeStart GT.Enter+ EV.Tick RT.Enter+ AT.Enter+ A1T.Enter+"));
        CHECK(run.ActiveIs("Root.A.A1"));
        CHECK(run.context.RunStatus() == Status::Running);
        CHECK(run.context.LastTickStatus() == Status::Running);
        CHECK(run.data.GlobalSlotCount() == 2);
        // 상태마다 매개변수 자리 하나와 task 자리(Root·A·A1 — 3 × 2).
        CHECK(run.data.ActiveSlotCount() == 6);
        const auto& globalEnter = tree.exec.log.Find("GT", TestCall::EnterState);
        CHECK(!globalEnter.state.IsValid() && globalEnter.status == Status::Running);
        const auto& rootEnter = tree.exec.log.Find("RT", TestCall::EnterState);
        CHECK(rootEnter.state.IsValid() && rootEnter.status == Status::Unset);
        // 자리는 template 기본값의 사본이다.
        CHECK(tree.exec.log.Find("EV", TestCall::Tick).value == EvaluatorDefaultValue + 1);
        CHECK(tree.exec.log.Find("AT", TestCall::EnterState).value == TaskDefaultValue);

        // Tick: evaluator → 전역 task → 뿌리 → 잎. instance는 Tick 사이에 남는다.
        tree.exec.log.Clear();
        CHECK(run.context.Tick(0.5f) == Status::Running);
        CHECK(CallsAre(tree.exec.log, "EV.Tick GT.Tick RT.Tick AT.Tick A1T.Tick"));
        CHECK(tree.exec.log.Find("EV", TestCall::Tick).value == EvaluatorDefaultValue + 2);
        CHECK(tree.exec.log.Find("AT", TestCall::Tick).value == TaskDefaultValue + 1);

        // Stop: 잎 → 뿌리 → 전역 task 역순 → evaluator 역순, 전환 결과는 Stopped.
        tree.exec.log.Clear();
        CHECK(run.context.Stop() == Status::Stopped);
        CHECK(CallsAre(tree.exec.log, "A1T.Exit+ AT.Exit+ RT.Exit+ GT.Exit+ EV.TreeStop"));
        const auto& exit = tree.exec.log.Find("AT", TestCall::ExitState);
        CHECK(exit.status == Status::Stopped && exit.value == TaskDefaultValue + 1);
        CHECK(run.context.RunStatus() == Status::Unset);
        CHECK(run.context.LastTickStatus() == Status::Failed);
        CHECK(run.context.ActiveStates().Num() == 0);
        CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);

        // 멈춘 tree의 Stop·Tick은 아무것도 부르지 않고 Unset이다.
        tree.exec.log.Clear();
        CHECK(run.context.Stop() == Status::Unset);
        CHECK(run.context.Tick(0.1f) == Status::Unset);
        CHECK(tree.exec.log.Size() == 0);

        // 다시 시작한 자리도 기본값에서 시작한다 — 앞 실행이 template 기본값을 바꾸지 않았다.
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(tree.exec.log.Find("AT", TestCall::Tick).value == TaskDefaultValue + 1);
        CHECK(tree.exec.log.Find("EV", TestCall::Tick).value == EvaluatorDefaultValue + 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_StartStop_Restart) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    StartStopTree tree(101);
    REQUIRE(tree.Ready());
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Tick(0.1f) == Status::Running);

        // 실행 중 Start는 먼저 멈추고 새로 시작한다(instance도 새로).
        tree.exec.log.Clear();
        CHECK(run.context.Start() == Status::Running);
        CHECK(CallsAre(tree.exec.log,
                       "A1T.Exit+ AT.Exit+ RT.Exit+ GT.Exit+ EV.TreeStop "
                       "EV.TreeStart GT.Enter+ EV.Tick RT.Enter+ AT.Enter+ A1T.Enter+"));
        CHECK(run.ActiveIs("Root.A.A1"));
        tree.exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(tree.exec.log.Find("AT", TestCall::Tick).value == 1);
        CHECK(tree.exec.log.Find("EV", TestCall::Tick).value == 2);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_StartStop_NoTemplate) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    StateTreeInstanceData data(allocator);
    StateTreeExecutionContext context(data);
    CHECK(context.Template() == nullptr);
    CHECK(context.Start() == StateTreeRunStatus::Failed);
    CHECK(context.Tick(0.1f) == StateTreeRunStatus::Failed);
    CHECK(context.Stop() == StateTreeRunStatus::Failed);
    CHECK(context.ActiveStates().Num() == 0);
    CHECK(logs.Count(LogLevel::Warning, "State Tree execution context has no template") == 3);
}

TEST(StateTreeExec_StartStop_GlobalTaskResult) {
    // 전역 task EnterState가 Running이 아니면 상태를 고르지 않고 전역을 멈춘 뒤 그 결과로 끝난다.
    uint64 id = 102;
    for (const Status result : {Status::Succeeded, Status::Failed, Status::Stopped}) {
        state_tree_test::TreeLogs logs;
        LogInstallScope installed(logs.logs);
        StartStopTree tree(id++);
        REQUIRE(tree.Ready());
        tree.Task(tree.gt)->enterResult = result;
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            CHECK(run.context.Start() == result);
            CHECK(CallsAre(tree.exec.log, "EV.TreeStart GT.Enter+ GT.Exit+ EV.TreeStop"));
            CHECK(tree.exec.log.Find("GT", TestCall::ExitState).status == result);
            CHECK(run.context.RunStatus() == result);
            CHECK(run.context.ActiveStates().Num() == 0);
            CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);
            tree.exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == result);
            CHECK(tree.exec.log.Size() == 0);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_StartStop_InitialSelectionFails) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    StartStopTree tree(110);
    REQUIRE(tree.Ready());
    REQUIRE(!tree.exec.EnterCondition(tree.root, "C", false).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        CHECK(run.context.Start() == Status::Failed);
        CHECK(
            CallsAre(tree.exec.log, "EV.TreeStart GT.Enter+ EV.Tick C.Test GT.Exit+ EV.TreeStop"));
        CHECK(tree.exec.log.Find("GT", TestCall::ExitState).status == Status::Failed);
        CHECK(run.context.RunStatus() == Status::Failed);
        CHECK(logs.Count(LogLevel::Error,
                         "State Tree ({Asset}) failed to select the initial state. Check that the "
                         "State Tree logic can always select a state at start.") == 1);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_StartStop_EnterFailureRetriesFromRoot) {
    // 뿌리 task EnterState Failed: 상태는 활성에 남고 tree는 Running이다. Tick의 완료 전환이 없어
    // 뿌리로 되돌아가며 한 Tick에 5번(판정 반복 상한) 다시 들어간다. 전역은 Sustained로 다시
    // 시작한다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(111);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle gt = exec.Task(ObjectHandle{}, "GT");
    const ObjectHandle rt = exec.Task(root, "RT");
    REQUIRE(!gt.IsNull() && !rt.IsNull());
    exec.Get<ProbeTask>(rt)->enterResult = Status::Failed;
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        CHECK(run.context.Start() == Status::Running);
        CHECK(CallsAre(exec.log, "GT.Enter+ RT.Enter+ RT.Completed"));
        CHECK(exec.log.Find("RT", TestCall::StateCompleted).status == Status::Failed);
        CHECK(run.ActiveIs("Root"));
        CHECK(run.context.LastTickStatus() == Status::Failed);

        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "GT.Tick "
                                 "RT.Exit+ GT.Exit= GT.Enter= RT.Enter+ RT.Completed "
                                 "RT.Exit+ GT.Exit= GT.Enter= RT.Enter+ RT.Completed "
                                 "RT.Exit+ GT.Exit= GT.Enter= RT.Enter+ RT.Completed "
                                 "RT.Exit+ GT.Exit= GT.Enter= RT.Enter+ RT.Completed "
                                 "RT.Exit+ GT.Exit= GT.Enter= RT.Enter+ RT.Completed"));
        CHECK(exec.log.Find("RT", TestCall::ExitState).status == Status::Failed);
        CHECK(logs.Count(LogLevel::Debug,
                         "Could not trigger completion transition, jump back to root state.") == 5);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_StartStop_AllocationFailure) {
    // 어느 할당이 실패해도 들어간 노드는 모두 나가고 남는 블록이 없다. 전역·상태 자리, 평가 범위
    // 버퍼, condition instance(A의 enter condition W — 상태 변화 event도 받는다, A1의 전환
    // condition TC)가 차례로 실패한다. A 자리나 W의 Enter event 묶음이 실패하면 뿌리 task와 전역이
    // 나가고 Start는 Failed다(W는 Enter 없이 Exit를 받지 않는다 — SRD34).
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    StartStopTree tree(112);
    REQUIRE(tree.Ready());
    const ObjectHandle w = tree.exec.EnterCondition(tree.a, "W", true);
    REQUIRE(MakeAllocating(tree.exec.Get<ProbeCondition>(w)));
    tree.exec.Get<ProbeCondition>(w)->stateChangeEvents = true;
    const ObjectHandle stay = tree.exec.Goto(tree.a1, Trigger::OnTick, tree.a1);
    REQUIRE(!stay.IsNull());
    REQUIRE(MakeAllocating(
        tree.exec.Get<ProbeCondition>(tree.exec.TransitionCondition(stay, "TC", false))));
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    uint64 needed = 0;
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        allocator.FailFrom(0);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Tick(0.1f) == Status::Running);
        REQUIRE(run.context.Stop() == Status::Stopped);
        needed = allocator.attempts;
    }

    REQUIRE(needed > 0);
    REQUIRE(allocator.live == 0);
    static constexpr const char* ConditionError =
        "State Tree ({Asset}) condition ({Node}) instance can't be made: {Code}";
    static constexpr const char* StartError = "State Tree ({Asset}) can't be started: {Code}";
    bool sawPartialEnter = false;
    bool sawEnterEventFailure = false;
    uint32 conditionErrors = 0;
    uint32 startErrors = 0;
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        tree.exec.log.Clear();
        // 시도마다 Warning 이상만 모은다(capture 기록 수 상한 안에 Error가 다 든다).
        state_tree_test::TreeLogs attemptLogs(LogLevel::Warning);
        LogInstallScope attemptInstalled(attemptLogs.logs);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            allocator.FailFrom(attempt);
            const Status started = run.context.Start();
            CHECK(started == Status::Running || started == Status::Failed);
            static_cast<void>(run.context.Tick(0.1f));
            static_cast<void>(run.context.Stop());
            CHECK(Balanced(tree.exec.log));
            CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);
            const uint32 attemptConditionErrors =
                attemptLogs.Count(LogLevel::Error, ConditionError);
            if (started == Status::Failed && tree.exec.log.Count("RT", TestCall::EnterState) == 1 &&
                tree.exec.log.Count("AT", TestCall::EnterState) == 0) {
                sawPartialEnter = true;
                CHECK(tree.exec.log.Count("RT", TestCall::ExitState) == 1);
                CHECK(tree.exec.log.Find("GT", TestCall::ExitState).status == Status::Failed);
                // 선택의 W 평가는 됐고 Enter event 묶음이 실패했다: W는 Enter·Exit 모두 없다.
                if (tree.exec.log.Count("W", TestCall::TestCondition) == 1 &&
                    attemptConditionErrors > 0) {
                    sawEnterEventFailure = true;
                    CHECK(tree.exec.log.Count("W", TestCall::EnterState) == 0);
                    CHECK(tree.exec.log.Count("W", TestCall::ExitState) == 0);
                }
            }

            // W는 Enter 없이 Exit를 받지 않는다. 상태 완료·나가기 묶음 실패면 그 event만 빠진다
            // (4.12절 3).
            const uint32 wEnter = tree.exec.log.Count("W", TestCall::EnterState);
            const uint32 wExit = tree.exec.log.Count("W", TestCall::ExitState);
            CHECK(wExit <= wEnter);
            CHECK(wExit == wEnter || attemptConditionErrors > 0);
            conditionErrors += attemptConditionErrors;
            startErrors += attemptLogs.Count(LogLevel::Error, StartError);
        }

        allocator.FailFrom(0);
        CHECK(allocator.live == 0);
    }

    CHECK(sawPartialEnter);
    CHECK(sawEnterEventFailure);
    // 전역 자리·평가 범위 버퍼 실패는 Start Error, condition instance 실패는 condition Error다.
    CHECK(startErrors >= 2);
    CHECK(conditionErrors >= 3);
}

} // namespace state_tree_exec_start_stop_tests_file

} // namespace rocks::test
