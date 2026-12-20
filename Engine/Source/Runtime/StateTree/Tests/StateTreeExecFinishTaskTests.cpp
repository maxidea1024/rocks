#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 5.7절, SR1c): FinishTask — 콜백별 끝내기(Tick·
// EnterState·TriggerTransitions·StateCompleted·ExitState), 두 번 끝내기의 높은 결과, 완료 제외
// task, 전역 task, 지금 노드가 아닌 task 거부(SRD39)(UE StateTree FinishTask 시험).
namespace rocks::test {

namespace state_tree_exec_finish_task_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeStopPoint;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Finish = StateTreeFinishTaskType;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* NotProcessedError =
    "State Tree ({Asset}) FinishTask was called for task '{Node}' that is not being processed";

// Root{A[T1], Done[DT], Fail[FT]}, 전역 GT다. A가 성공하면 Done, 실패하면 Fail이다.
struct FinishTree {
    explicit FinishTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        a = exec.Child(root, "A");
        done = exec.Child(root, "Done");
        fail = exec.Child(root, "Fail");
        global = exec.Task(ObjectHandle{}, "GT");
        t1 = exec.Task(a, "T1");
        toFail = exec.Goto(a, Trigger::OnStateFailed, fail);
        ready = exec.scene.registered && !global.IsNull() && !t1.IsNull() && !toFail.IsNull() &&
                !exec.Task(done, "DT").IsNull() && !exec.Task(fail, "FT").IsNull() &&
                !exec.Goto(a, Trigger::OnStateSucceeded, done).IsNull();
    }

    // task가 콜백 point에서 type으로 끝내게 한다.
    ProbeTask* Finisher(ObjectHandle task, ProbeStopPoint point,
                        Finish type = Finish::Succeeded) noexcept {
        ProbeTask* probe = exec.Get<ProbeTask>(task);
        probe->finishIn = point;
        probe->finishType = type;
        probe->shouldAffectTransitions = point == ProbeStopPoint::TriggerTransitions;
        return probe;
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle done;
    ObjectHandle fail;
    ObjectHandle global;
    ObjectHandle t1;
    ObjectHandle toFail;
    bool ready = false;
};

// exec를 빌드해 시작하고 기록을 비운 뒤 ticks번 Tick한다. 마지막 결과가 status이고 활성 경로가
// path인지다(멈추고 블록이 남지 않음까지).
bool RunsTo(ExecScene& exec, uint32 ticks, Status status, StringView path) noexcept {
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    if (templ.Get() == nullptr) {
        return false;
    }

    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    bool matched = false;
    {
        ExecRun run(templ, allocator);
        if (!run.ready || run.context.Start() != Status::Running) {
            return false;
        }

        exec.log.Clear();
        Status last = Status::Running;
        for (uint32 tick = 0; tick < ticks; ++tick) {
            last = run.context.Tick(0.1f);
        }

        matched = last == status && run.ActiveIs(path);
        if (!matched) {
            test::RecordFailure("tick result or active path differs", __FILE__, __LINE__);
        }

        // 기록은 Tick까지만 본다 — 끝 Stop의 나가기는 버린다.
        const uint32 tickRecords = exec.log.Size();
        static_cast<void>(run.context.Stop());
        exec.log.Truncate(tickRecords);
    }

    return matched && allocator.live == 0;
}

} // namespace

TEST(StateTreeExec_FinishTask_InTick) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // Tick 안에서 끝내면 같은 Tick의 완료 전환이다(콜백이 Running을 돌려줘도 끝낸 값이 남는다).
    for (const Finish type : {Finish::Succeeded, Finish::Failed}) {
        FinishTree tree(type == Finish::Succeeded ? 1100 : 1101);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::Tick, type);
        CHECK(RunsTo(tree.exec, 1, Status::Running,
                     type == Finish::Succeeded ? "Root.Done" : "Root.Fail"));
        CHECK(tree.exec.log.Find("T1", TestCall::StateCompleted).status ==
              (type == Finish::Succeeded ? Status::Succeeded : Status::Failed));
    }

    // 실패 전환이 없으면 뿌리 되돌림이 A를 새로 고른다.
    {
        FinishTree tree(1102);
        REQUIRE(tree.ready);
        tree.exec.Get<StateTreeTransition>(tree.toFail)->transitionEnabled = false;
        tree.Finisher(tree.t1, ProbeStopPoint::Tick, Finish::Failed);
        CHECK(RunsTo(tree.exec, 1, Status::Running, "Root.A"));
        CHECK(CallsAre(tree.exec.log, "T1.Exit+ T1.Enter+",
                       Calls(TestCall::EnterState, TestCall::ExitState)));
    }

    // 한 콜백에서 두 번 끝내면 높은 결과다(같은 값·Succeeded 뒤 Failed·Failed 뒤 Succeeded).
    uint64 id = 1103;
    for (const Finish second : {Finish::Succeeded, Finish::Failed}) {
        for (const Finish first : {Finish::Succeeded, Finish::Failed}) {
            FinishTree tree(id++);
            REQUIRE(tree.ready);
            ProbeTask* probe = tree.Finisher(tree.t1, ProbeStopPoint::Tick, first);
            probe->finishTwice = true;
            probe->finishSecondType = second;
            const bool succeeded = first == Finish::Succeeded && second == Finish::Succeeded;
            CHECK(RunsTo(tree.exec, 1, Status::Running, succeeded ? "Root.Done" : "Root.Fail"));
        }
    }

    // 완료 제외 task를 끝내도 상태는 Running이다.
    {
        FinishTree tree(1107);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::Tick)->consideredForCompletion = false;
        REQUIRE(!tree.exec.Task(tree.a, "T2").IsNull());
        CHECK(RunsTo(tree.exec, 2, Status::Running, "Root.A"));
        CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 1);
        CHECK(tree.exec.log.Count("T2", TestCall::Tick) == 2);
    }

    // 둘째 task가 끝내면 둘째 칸이다 — 완료 제외 T1 칸에 쓰면 Running이 남는다.
    {
        FinishTree tree(1113);
        REQUIRE(tree.ready);
        tree.exec.Get<ProbeTask>(tree.t1)->consideredForCompletion = false;
        const ObjectHandle t2 = tree.exec.Task(tree.a, "T2");
        REQUIRE(!t2.IsNull());
        tree.Finisher(t2, ProbeStopPoint::Tick);
        CHECK(RunsTo(tree.exec, 1, Status::Running, "Root.Done"));
    }
}

TEST(StateTreeExec_FinishTask_OtherCallbacks) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // EnterState 안: 들어가기 결과가 끝낸 값이다 — 다음 Tick은 tick 없이 완료 전환이다.
    {
        FinishTree tree(1110);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::EnterState);
        CHECK(RunsTo(tree.exec, 1, Status::Running, "Root.Done"));
        CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 0);
    }

    // TriggerTransitions 안: 같은 판정의 완료 전환이다.
    {
        FinishTree tree(1111);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, 1, Status::Running, "Root.Done"));
        CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 1);
        CHECK(tree.exec.log.Find("T1", TestCall::ExitState).status == Status::Running);
    }

    // StateCompleted 안: 다른 task의 성공 뒤 실패로 끝내면 상태가 실패다.
    {
        FinishTree tree(1112);
        REQUIRE(tree.ready);
        tree.exec.Get<ProbeTask>(tree.t1)->tickResult = Status::Succeeded;
        const ObjectHandle t2 = tree.exec.Task(tree.a, "T2");
        REQUIRE(!t2.IsNull());
        tree.Finisher(t2, ProbeStopPoint::StateCompleted, Finish::Failed);
        CHECK(RunsTo(tree.exec, 1, Status::Running, "Root.Fail"));
    }
}

TEST(StateTreeExec_FinishTask_InExitState) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // ExitState 안에서 끝내도 다시 닫지 않는다(UE "finish in exit state" 세 경우).
    // 1) 다른 상태로 나가면 그 상태는 빠진다.
    {
        FinishTree tree(1120);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::ExitState);
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            run.context.RequestTransition(StateNamed(*templ, "Done"));
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.ActiveIs("Root.Done"));
            CHECK(tree.exec.log.Count("T1", TestCall::StateCompleted) == 0);
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
    }

    // 2) Changed로 다시 들어간 같은 상태는 칸이 초기화된다.
    {
        FinishTree tree(1121);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::ExitState);
        const ObjectHandle again = tree.exec.Goto(tree.a, Trigger::OnTick, tree.a);
        REQUIRE(!again.IsNull());
        tree.exec.Get<StateTreeTransition>(again)->reactivateTargetState =
            StateTreeTransitionChangeTypeRules::ForceChanged;
        CHECK(RunsTo(tree.exec, 2, Status::Running, "Root.A"));
        CHECK(tree.exec.log.Count("DT", TestCall::EnterState) == 0);
        CHECK(tree.exec.log.Count("T1", TestCall::EnterState) == 2);
    }

    // 3) Sustained로 남는 상태는 칸이 남아 Sustained 들어가기 결과가 끝낸 값이다 — 같은 Tick의
    // 다음 판정 반복이 완료 전환을 한다.
    {
        FinishTree tree(1122);
        REQUIRE(tree.ready);
        tree.Finisher(tree.t1, ProbeStopPoint::ExitState);
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            run.context.RequestTransition(StateNamed(*templ, "A"));
            tree.exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.ActiveIs("Root.Done"));
            CHECK(CallsAre(tree.exec.log, "T1.Exit= T1.Enter= T1.Exit+ DT.Enter+",
                           Calls(TestCall::EnterState, TestCall::ExitState)));
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_FinishTask_GlobalTask) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 전역 task Tick 안 끝냄은 tree를 그 결과로 멈춘다.
    {
        FinishTree tree(1130);
        REQUIRE(tree.ready);
        tree.Finisher(tree.global, ProbeStopPoint::Tick);
        CHECK(RunsTo(tree.exec, 1, Status::Succeeded, ""));
    }

    // evaluator 뒤 둘째 전역 task가 끝내면 그 칸이다(완료 제외 GT 칸이 아니다). Failed도 같다.
    for (const Finish type : {Finish::Succeeded, Finish::Failed}) {
        FinishTree tree(type == Finish::Succeeded ? 1133 : 1134);
        REQUIRE(tree.ready);
        REQUIRE(!tree.exec.Evaluator("EV").IsNull());
        tree.exec.Get<ProbeTask>(tree.global)->consideredForCompletion = false;
        const ObjectHandle second = tree.exec.Task(ObjectHandle{}, "GT2");
        REQUIRE(!second.IsNull());
        tree.Finisher(second, ProbeStopPoint::Tick, type);
        CHECK(RunsTo(tree.exec, 1, type == Finish::Succeeded ? Status::Succeeded : Status::Failed,
                     ""));
    }

    // Start의 전역 task 들어가기 안 끝냄은 Start 결과다.
    for (const Finish type : {Finish::Succeeded, Finish::Failed}) {
        FinishTree tree(type == Finish::Succeeded ? 1131 : 1132);
        REQUIRE(tree.ready);
        tree.Finisher(tree.global, ProbeStopPoint::EnterState, type);
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            CHECK(run.context.Start() ==
                  (type == Finish::Succeeded ? Status::Succeeded : Status::Failed));
            CHECK(run.context.ActiveStates().IsEmpty());
            CHECK(tree.exec.log.Count("T1", TestCall::EnterState) == 0);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_FinishTask_NotProcessed) {
    // 지금 콜백 중인 노드가 아닌 task는 Error 뒤 무시한다(SRD39): 다른 task, 콜백 안에서 새로 만든
    // 문맥, 콜백 밖.
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    FinishTree tree(1140);
    REQUIRE(tree.ready);
    const StateTreeRuntimeTask* first = nullptr;
    tree.exec.Get<ProbeTask>(tree.t1)->publishSelf = &first;
    const ObjectHandle t2 = tree.exec.Task(tree.a, "T2");
    const ObjectHandle t3 = tree.exec.Task(tree.a, "T3");
    REQUIRE(!t2.IsNull() && !t3.IsNull());
    tree.Finisher(t2, ProbeStopPoint::Tick)->finishOther = &first;
    tree.Finisher(t3, ProbeStopPoint::Tick)->freshContext = true;
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    REQUIRE(first != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.A"));
        CHECK(logs.Count(LogLevel::Error, NotProcessedError) == 2);
        run.context.FinishTask(*first, Finish::Succeeded);
        CHECK(logs.Count(LogLevel::Error, NotProcessedError) == 3);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.A"));
        static_cast<void>(run.context.Stop());
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_exec_finish_task_tests_file

} // namespace rocks::test
