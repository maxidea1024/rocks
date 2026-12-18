#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 4.14절, SR1b): 전환 판정 — OnTick 우선순위와 잎
// 먼저, None 대상, 완료 handle 대상, 완료 전환 받기, 뿌리 되돌림과 실패, 판정 반복 상한, 뿌리 완료
// 뒤 전역 Sustained 재시작, NextSelectableState fallback, 다른 뿌리 전환의 전역 유지(자리·완료 칸),
// task 처리기 순서(UE TransitionPriority·RegularTransitions·TransitionToNone·TransitionTypes·
// TransitionNextSelectableState·Transition_DifferentRoot_GlobalTask).
namespace rocks::test {

namespace state_tree_exec_transition_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Priority = StateTreeTransitionPriority;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

// 들어가기·나가기 기록만 본다.
constexpr uint32 EnterExit = Calls(TestCall::EnterState, TestCall::ExitState);

// exec를 빌드해 시작하고 ticks번 Tick한 뒤 활성 경로가 path인지다(멈추고 블록이 남지 않음까지).
bool RunsTo(ExecScene& exec, uint32 ticks, StringView path) noexcept {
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

        for (uint32 tick = 0; tick < ticks; ++tick) {
            static_cast<void>(run.context.Tick(0.1f));
        }

        matched = run.ActiveIs(path);
        static_cast<void>(run.context.Stop());
    }

    return matched && allocator.live == 0;
}

} // namespace

TEST(StateTreeExec_Transitions_OnTickPriority) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 같은 우선순위면 잎 상태 전환이 먼저다. 높은 우선순위는 뿌리 쪽이어도 이긴다.
    for (const Priority rootPriority : {Priority::Normal, Priority::High}) {
        ExecScene exec(rootPriority == Priority::Normal ? 400 : 401);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle x = exec.Child(root, "X");
        const ObjectHandle y = exec.Child(root, "Y");
        REQUIRE(!exec.Task(a, "AT").IsNull());
        REQUIRE(!exec.Goto(root, Trigger::OnTick, x, rootPriority).IsNull());
        REQUIRE(!exec.Goto(a, Trigger::OnTick, y).IsNull());
        CHECK(RunsTo(exec, 1, rootPriority == Priority::Normal ? "Root.Y" : "Root.X"));
    }

    // 한 상태의 [Normal → A, High → B]가 둘 다 참이면 B다(뒤의 높은 우선순위가 요청을 바꾼다).
    {
        ExecScene exec(402);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle start = exec.Child(root, "S");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle b = exec.Child(root, "B");
        REQUIRE(!exec.Task(start, "ST").IsNull());
        REQUIRE(!exec.Goto(start, Trigger::OnTick, a).IsNull());
        REQUIRE(!exec.Goto(start, Trigger::OnTick, b, Priority::High).IsNull());
        CHECK(RunsTo(exec, 1, "Root.B"));
    }

    // 꺼진 전환·거짓 condition 전환은 요청하지 않는다.
    {
        ExecScene exec(403);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle start = exec.Child(root, "S");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle b = exec.Child(root, "B");
        REQUIRE(!exec.Task(start, "ST").IsNull());
        const ObjectHandle toA = exec.Goto(start, Trigger::OnTick, a, Priority::High);
        REQUIRE(!toA.IsNull());
        exec.Get<StateTreeTransition>(toA)->transitionEnabled = false;
        const ObjectHandle toB = exec.Goto(start, Trigger::OnTick, b);
        REQUIRE(!exec.TransitionCondition(toB, "No", false).IsNull());
        CHECK(RunsTo(exec, 2, "Root.S"));
        CHECK(exec.log.Count("No", TestCall::TestCondition) == 2);
    }
}

TEST(StateTreeExec_Transitions_NoneAndCompletionTargets) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // None 대상 전환은 빈 요청으로 낮은 전환을 가린다(TransitionToNone).
    {
        ExecScene exec(410);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle x = exec.Child(root, "X");
        REQUIRE(!exec.Task(a, "AT").IsNull());
        REQUIRE(
            !exec.Link(a, Trigger::OnTick, Type::None, ObjectHandle{}, Priority::High).IsNull());
        REQUIRE(!exec.Goto(root, Trigger::OnTick, x).IsNull());
        CHECK(RunsTo(exec, 2, "Root.A"));
        CHECK(exec.log.Count("AT", TestCall::ExitState) == 1);
    }

    // Succeeded·Failed 대상은 tree를 그 결과로 끝낸다(상태·전역을 Changed로 나감).
    uint64 id = 411;
    for (const Type type : {Type::Succeeded, Type::Failed}) {
        const Status result = type == Type::Succeeded ? Status::Succeeded : Status::Failed;
        ExecScene exec(id++);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        REQUIRE(!exec.Task(ObjectHandle{}, "GT").IsNull());
        REQUIRE(!exec.Task(a, "AT").IsNull());
        REQUIRE(!exec.Link(a, Trigger::OnTick, type).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == result);
            CHECK(CallsAre(exec.log, "AT.Exit+ GT.Exit+", EnterExit));
            CHECK(exec.log.Find("AT", TestCall::ExitState).status == Status::Running);
            CHECK(run.context.RunStatus() == result);
            CHECK(run.context.ActiveStates().Num() == 0);
            // 기록은 반복마다 쌓인다(같은 capture).
            CHECK(logs.Count(LogLevel::Debug,
                             "Transition on state '{State}' -> state '{Target}'") == id - 411);
            exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == result);
            CHECK(exec.log.Size() == 0);
            CHECK(run.context.Stop() == result);
            CHECK(run.context.RunStatus() == Status::Unset);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_Transitions_CompletionTriggers) {
    // 완료 전환 받기: Succeeded는 OnStateSucceeded·OnStateCompleted, Failed는 OnStateFailed·
    // OnStateCompleted, Stopped는 OnStateCompleted만. 순서대로 첫 받기가 이긴다.
    struct Case {
        Status taskResult;
        bool completedFirst;
        const char* path;
    };

    const Case cases[] = {
        {Status::Succeeded, false, "Root.S1"}, {Status::Failed, false, "Root.F1"},
        {Status::Stopped, false, "Root.C1"},   {Status::Succeeded, true, "Root.C1"},
        {Status::Failed, true, "Root.C1"},
    };
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    uint64 id = 420;
    for (const Case& item : cases) {
        ExecScene exec(id++);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle s1 = exec.Child(root, "S1");
        const ObjectHandle f1 = exec.Child(root, "F1");
        const ObjectHandle c1 = exec.Child(root, "C1");
        const ObjectHandle at = exec.Task(a, "AT");
        REQUIRE(!at.IsNull());
        exec.Get<ProbeTask>(at)->tickResult = item.taskResult;
        for (const ObjectHandle state : {s1, f1, c1}) {
            REQUIRE(!exec.Task(state, "Wait").IsNull());
        }

        if (item.completedFirst) {
            REQUIRE(!exec.Goto(a, Trigger::OnStateCompleted, c1).IsNull());
        }

        REQUIRE(!exec.Goto(a, Trigger::OnStateSucceeded, s1).IsNull());
        REQUIRE(!exec.Goto(a, Trigger::OnStateFailed, f1).IsNull());
        if (!item.completedFirst) {
            REQUIRE(!exec.Goto(a, Trigger::OnStateCompleted, c1).IsNull());
        }

        CHECK(RunsTo(exec, 1, item.path));
    }

    // 잎에 받는 전환이 없으면 부모 쪽으로 찾는다.
    {
        ExecScene exec(430);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle a1 = exec.Child(a, "A1");
        const ObjectHandle done = exec.Child(root, "Done");
        const ObjectHandle leaf = exec.Task(a1, "LT");
        REQUIRE(!leaf.IsNull() && !exec.Task(done, "DT").IsNull());
        exec.Get<ProbeTask>(leaf)->tickResult = Status::Succeeded;
        REQUIRE(!exec.Goto(a, Trigger::OnStateSucceeded, done).IsNull());
        CHECK(RunsTo(exec, 1, "Root.Done"));
    }
}

TEST(StateTreeExec_Transitions_RootFallback) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 받는 완료 전환이 없으면 뿌리로 되돌아가 끝난 상태를 새로 들어간다.
    {
        ExecScene exec(440);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle rt = exec.Task(root, "RT");
        const ObjectHandle at = exec.Task(a, "AT");
        REQUIRE(!rt.IsNull() && !at.IsNull());
        exec.Get<ProbeTask>(at)->tickResult = Status::Succeeded;
        CHECK(RunsTo(exec, 1, "Root.A"));
        CHECK(CallsAre(
            exec.log, "RT.Enter+ AT.Enter+ AT.Exit+ RT.Exit= RT.Enter= AT.Enter+ AT.Exit+ RT.Exit+",
            EnterExit));
        CHECK(logs.Count(LogLevel::Debug,
                         "Could not trigger completion transition, jump back to root state.") == 1);
    }

    // 뿌리를 다시 고르지 못하면 Warning 뒤 Failed로 멈춘다 — 판정 반복마다 한 번(5).
    {
        ExecScene exec(441);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle at = exec.Task(a, "AT");
        const ObjectHandle gate = exec.EnterCondition(root, "Gate", true);
        REQUIRE(!at.IsNull() && !gate.IsNull());
        exec.Get<ProbeTask>(at)->tickResult = Status::Succeeded;
        bool open = true;
        exec.Get<ProbeCondition>(gate)->resultSource = &open;
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            open = false;
            CHECK(run.context.Tick(0.1f) == Status::Failed);
            CHECK(exec.log.Find("AT", TestCall::ExitState).status == Status::Failed);
            CHECK(run.context.RunStatus() == Status::Unset);
            CHECK(logs.Count(LogLevel::Warning, "State Tree ({Asset}) failed to select the root "
                                                "state. Stopping the tree with failure.") == 5);
            // 앞 블록의 되돌림 1번이 같은 capture에 있다.
            CHECK(logs.Count(LogLevel::Debug,
                             "Could not trigger completion transition, jump back to root state.") ==
                  1 + 5);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_Transitions_IterationLimit) {
    // 들어가기가 Running이 아니면 한 Tick 안에서 다시 판정한다 — 5번까지(task TriggerTransitions
    // 5번, 뿌리 되돌림 5번).
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(450);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle rt = exec.Task(root, "RT");
    const ObjectHandle at = exec.Task(a, "AT");
    REQUIRE(!rt.IsNull() && !at.IsNull());
    exec.Get<ProbeTask>(rt)->shouldAffectTransitions = true;
    exec.Get<ProbeTask>(at)->enterResult = Status::Succeeded;
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.LastTickStatus() == Status::Succeeded);
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(exec.log.Count("RT", TestCall::TriggerTransitions) == 5);
        CHECK(exec.log.Count("AT", TestCall::EnterState) == 5);
        // 끝나지 않은 뿌리는 대상이라 Sustained로 다시 들어간다(공통 조상 위가 아니다).
        CHECK(exec.log.Count("RT", TestCall::EnterState) == 5);
        CHECK(exec.log.Find("RT", TestCall::EnterState, 4).changeType ==
              StateTreeStateChangeType::Sustained);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_Transitions_RootCompletionRestartsGlobals) {
    // 뿌리 상태가 끝나 다시 들어가면 전역을 Sustained로 멈췄다가 다시 시작한다(전역 자리는 둔다).
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(460);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(!exec.Evaluator("EV").IsNull());
    REQUIRE(!exec.Task(ObjectHandle{}, "GT").IsNull());
    const ObjectHandle rt = exec.Task(root, "RT");
    REQUIRE(!rt.IsNull());
    exec.Get<ProbeTask>(rt)->tickResult = Status::Succeeded;
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log,
                       "EV.Tick GT.Tick RT.Tick RT.Completed RT.Exit+ GT.Exit= EV.TreeStop "
                       "EV.TreeStart GT.Enter= RT.Enter+"));
        CHECK(exec.log.Find("EV", TestCall::TreeStart).value == 2);
        CHECK(exec.log.Find("GT", TestCall::EnterState).value == 1);
        CHECK(run.ActiveIs("Root"));
        exec.log.Clear();
        CHECK(run.context.Stop() == Status::Stopped);
        CHECK(CallsAre(exec.log, "RT.Exit+ GT.Exit+ EV.TreeStop"));
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_Transitions_NextSelectableState) {
    // NextSelectableState: 다음 형제가 enter condition으로 거부하면 그 뒤 형제로 간다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(470);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    const ObjectHandle c = exec.Child(root, "C");
    REQUIRE(!exec.Task(a, "AT").IsNull() && !exec.Task(c, "CT").IsNull());
    REQUIRE(!exec.EnterCondition(b, "No", false).IsNull());
    REQUIRE(!exec.Link(a, Trigger::OnTick, Type::NextSelectableState).IsNull());
    CHECK(RunsTo(exec, 1, "Root.C"));

    // 대상 종류가 NextState면 fallback이 없어 머문다.
    ExecScene plain(471);
    REQUIRE(plain.scene.registered);
    const ObjectHandle plainRoot = plain.Root("Root");
    const ObjectHandle plainA = plain.Child(plainRoot, "A");
    const ObjectHandle plainB = plain.Child(plainRoot, "B");
    REQUIRE(!plain.Child(plainRoot, "C").IsNull());
    REQUIRE(!plain.Task(plainA, "AT").IsNull());
    REQUIRE(!plain.EnterCondition(plainB, "No", false).IsNull());
    REQUIRE(!plain.Link(plainA, Trigger::OnTick, Type::NextState).IsNull());
    CHECK(RunsTo(plain, 1, "Root.A"));
}

TEST(StateTreeExec_Transitions_DifferentRoot) {
    // 다른 맨 위 뿌리로 가는 전환은 전역 노드·전역 자리를 그대로 둔다(SRD22). 새 뿌리 상태에 task가
    // 없어도 Stop은 전역 task를 나간다. 새 뿌리에서의 뿌리 되돌림은 첫 뿌리로 가는 새 뿌리
    // 전환이다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(480);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle other = exec.Root("Other");
    const ObjectHandle o = exec.Child(other, "O");
    REQUIRE(!exec.Evaluator("EV").IsNull());
    REQUIRE(!exec.Task(ObjectHandle{}, "GT").IsNull());
    REQUIRE(!exec.Task(root, "RT").IsNull() && !exec.Task(a, "AT").IsNull());
    REQUIRE(!exec.Goto(a, Trigger::OnTick, o).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "EV.Tick GT.Tick RT.Tick AT.Tick AT.Exit+ RT.Exit+"));
        CHECK(run.ActiveIs("Other.O"));

        // 새 뿌리의 task 없는 잎은 다음 Tick에 끝나고 뿌리 되돌림이 첫 뿌리로 간다(전역 유지).
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "EV.Tick GT.Tick RT.Enter+ AT.Enter+"));
        CHECK(exec.log.Find("EV", TestCall::Tick).value == 3);
        CHECK(exec.log.Find("GT", TestCall::Tick).value == 2);
        CHECK(run.ActiveIs("Root.A"));
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);

    // task 없는 새 뿌리에서 바로 Stop해도 전역 task가 나간다.
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        exec.log.Clear();
        CHECK(run.context.Stop() == Status::Stopped);
        CHECK(CallsAre(exec.log, "GT.Exit+ EV.TreeStop"));
    }

    CHECK(allocator.live == 0);

    // 전역 완료 칸도 그대로다: 완료에 들지 않는 전역 task GD가 끝난 뒤 새 뿌리로 오가도 GD는 다시
    // tick하지 않는다(칸이 새로 만들어지면 Running으로 돌아가 다시 tick한다).
    ExecScene kept(481);
    REQUIRE(kept.scene.registered);
    const ObjectHandle keptRoot = kept.Root("Root");
    const ObjectHandle keptA = kept.Child(keptRoot, "A");
    const ObjectHandle keptOther = kept.Root("Other");
    const ObjectHandle keptO = kept.Child(keptOther, "O");
    REQUIRE(!kept.Task(ObjectHandle{}, "GT").IsNull() && !kept.Task(keptA, "AT").IsNull());
    const ObjectHandle done = kept.Task(ObjectHandle{}, "GD");
    REQUIRE(!done.IsNull());
    kept.Get<ProbeTask>(done)->tickResult = Status::Succeeded;
    kept.Get<ProbeTask>(done)->consideredForCompletion = false;
    REQUIRE(!kept.Goto(keptA, Trigger::OnTick, keptO).IsNull());
    const SharedPtr<const StateTreeTemplate> keptTempl = kept.Build();
    REQUIRE(keptTempl.Get() != nullptr);
    state_tree_test::TreeLiveAllocator keptAllocator(kept.scene.env.allocator);
    {
        ExecRun run(keptTempl, keptAllocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        for (uint32 tick = 0; tick < 4; ++tick) {
            CHECK(run.context.Tick(0.1f) == Status::Running);
        }

        CHECK(kept.log.Count("GT", TestCall::Tick) == 4);
        CHECK(kept.log.Count("GD", TestCall::Tick) == 1);
        CHECK(kept.log.Count("GD", TestCall::EnterState) == 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(keptAllocator.live == 0);
}

TEST(StateTreeExec_Transitions_HandlerOrder) {
    // task 처리기: 우선순위 높은 것부터, 같으면 잎 → 뿌리·상태 안 역순, 전역 task는 끝에 모은다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(490);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle gt = exec.Task(ObjectHandle{}, "GT");
    const ObjectHandle r = exec.Task(root, "R");
    const ObjectHandle t1 = exec.Task(a, "T1");
    const ObjectHandle t2 = exec.Task(a, "T2");
    const ObjectHandle t3 = exec.Task(a, "T3");
    REQUIRE(!gt.IsNull() && !r.IsNull() && !t1.IsNull() && !t2.IsNull() && !t3.IsNull());
    for (const ObjectHandle task : {gt, r, t1, t2, t3}) {
        exec.Get<ProbeTask>(task)->shouldAffectTransitions = true;
    }

    exec.Get<ProbeTask>(r)->transitionHandlingPriority = Priority::Low;
    exec.Get<ProbeTask>(t3)->transitionHandlingPriority = Priority::High;
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "T3.Trigger T2.Trigger T1.Trigger GT.Trigger R.Trigger",
                       Calls(TestCall::TriggerTransitions)));
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_exec_transition_tests_file

} // namespace rocks::test
