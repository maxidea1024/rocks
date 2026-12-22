#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 5.7절, SR1c): RequestTransition — 판정 안 바로
// 처리(소스·우선순위·완료·None 대상), 판정 밖 대기열(소스 뿌리·지금 상태, 다음 반복 소비, 빠진
// 소스 무시, 순서·우선순위·상한, Stop·Start가 비움), 거부(condition 안 SRD37, frame 없음·활성 없음)
// (UE StateTree RequestTransition 시험).
namespace rocks::test {

namespace state_tree_exec_request_transition_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeStopPoint;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Priority = StateTreeTransitionPriority;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr uint32 EnterExit = Calls(TestCall::EnterState, TestCall::ExitState);

constexpr const char* ConditionRequestError = "State Tree ({Asset}) can't request a transition "
                                              "while conditions or considerations are evaluated";
constexpr const char* NoFrameWarning =
    "State Tree ({Asset}) can't request a transition without an active frame. Start() must be "
    "called before requesting a transition.";
constexpr const char* NoActiveWarning =
    "State Tree ({Asset}) can't request a transition without an active state. Start() must be "
    "called before requesting a transition.";
constexpr const char* QueueFullError =
    "State Tree ({Asset}) has too many transition requests ({Count} pending). Dropping request.";

// Root{B[BT]{C[CT], I[IT]}, X[XT]}, P[PT], 전역 GT다. 시작하면 Root.B.C다. target은 probe 요청
// 대상 칸이다(빌드 뒤 정한다).
struct RequestTree {
    explicit RequestTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        b = exec.Child(root, "B");
        c = exec.Child(b, "C");
        i = exec.Child(b, "I");
        x = exec.Child(root, "X");
        p = exec.Root("P");
        global = exec.Task(ObjectHandle{}, "GT");
        bt = exec.Task(b, "BT");
        ct = exec.Task(c, "CT");
        ready = exec.scene.registered && !global.IsNull() && !bt.IsNull() && !ct.IsNull() &&
                !exec.Task(i, "IT").IsNull() && !exec.Task(x, "XT").IsNull() &&
                !exec.Task(p, "PT").IsNull();
    }

    // task가 콜백 point에서 target으로 요청하게 한다(TriggerTransitions면 전환 처리기가 된다).
    ProbeTask* Requester(ObjectHandle task, ProbeStopPoint point,
                         Priority priority = Priority::Normal) noexcept {
        ProbeTask* probe = exec.Get<ProbeTask>(task);
        probe->requestIn = point;
        probe->requestTarget = &target;
        probe->requestPriority = priority;
        probe->shouldAffectTransitions = point == ProbeStopPoint::TriggerTransitions;
        return probe;
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle b;
    ObjectHandle c;
    ObjectHandle i;
    ObjectHandle x;
    ObjectHandle p;
    ObjectHandle global;
    ObjectHandle bt;
    ObjectHandle ct;
    StateTreeStateHandle target;
    bool ready = false;
};

// 이름의 handle이다(Succeeded·Failed는 완료 handle, 빈 글은 무효 — None 대상).
StateTreeStateHandle TargetNamed(const StateTreeTemplate& templ, StringView name) noexcept {
    if (name == "Succeeded") {
        return StateTreeStateHandle::Succeeded();
    }

    if (name == "Failed") {
        return StateTreeStateHandle::Failed();
    }

    return name.IsEmpty() ? StateTreeStateHandle{} : StateNamed(templ, name);
}

// exec를 빌드하고 target을 targetName으로 정해 시작한 뒤 기록을 비우고 ticks번 Tick한다. 마지막
// Tick 결과가 status이고 활성 경로가 path인지다(멈추고 블록이 남지 않음까지).
bool RunsTo(ExecScene& exec, StateTreeStateHandle& target, StringView targetName, uint32 ticks,
            Status status, StringView path) noexcept {
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    if (templ.Get() == nullptr) {
        return false;
    }

    target = TargetNamed(*templ, targetName);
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

TEST(StateTreeExec_RequestTransition_DirectDefaultRules) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // B의 task가 TriggerTransitions에서 요청한다(소스 B — 바로 처리).
    {
        // 형제 I: 공통 조상 B는 그대로, C만 나간다.
        RequestTree tree(1000);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.B.I"));
        CHECK(CallsAre(tree.exec.log, "CT.Exit+ IT.Enter+", EnterExit));
    }

    {
        // 활성 C 재선택: C만 Sustained로 나갔다 들어간다.
        RequestTree tree(1001);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "C", 1, Status::Running, "Root.B.C"));
        CHECK(CallsAre(tree.exec.log, "CT.Exit= CT.Enter=", EnterExit));
    }

    {
        // B 자신: B·C가 Sustained다.
        RequestTree tree(1002);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "B", 1, Status::Running, "Root.B.C"));
        CHECK(tree.exec.log.Find("BT", TestCall::EnterState).changeType ==
              StateTreeStateChangeType::Sustained);
        CHECK(tree.exec.log.Count("CT", TestCall::ExitState) == 1);
    }

    {
        // 바깥 X: B·C가 Changed로 나간다.
        RequestTree tree(1003);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "X", 1, Status::Running, "Root.X"));
        CHECK(CallsAre(tree.exec.log, "CT.Exit+ BT.Exit+ XT.Enter+", EnterExit));
    }

    {
        // 다른 뿌리 P: 새 뿌리 전환이고 전역은 그대로다.
        RequestTree tree(1004);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "P", 1, Status::Running, "P"));
        CHECK(CallsAre(tree.exec.log, "CT.Exit+ BT.Exit+ PT.Enter+", EnterExit));
    }

    {
        // 끝난 B가 소스면 B는 새 상태다(완료된 소스는 공통 조상이 아니다).
        RequestTree tree(1005);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions)->tickResult = Status::Succeeded;
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.B.I"));
        CHECK(CallsAre(tree.exec.log, "CT.Exit+ BT.Exit+ BT.Enter+ IT.Enter+", EnterExit));
    }

    {
        // 끝난 B 위에서 C가 소스면 선택이 실패한다 — 완료 판정의 뿌리 되돌림이 B·C를 새로 고른다.
        RequestTree tree(1006);
        REQUIRE(tree.ready);
        tree.exec.Get<ProbeTask>(tree.bt)->tickResult = Status::Succeeded;
        tree.Requester(tree.ct, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.B.C"));
        CHECK(CallsAre(tree.exec.log, "CT.Exit+ BT.Exit+ BT.Enter+ CT.Enter+", EnterExit));
    }

    // 전역 task 처리기의 요청은 소스가 frame 뿌리다 — 끝난 B 아래로 가도 B를 새로 골라 성공한다
    // (소스가 C면 1006처럼 실패해 Root.B.C다).
    {
        RequestTree tree(1007);
        REQUIRE(tree.ready);
        tree.exec.Get<ProbeTask>(tree.bt)->tickResult = Status::Succeeded;
        tree.Requester(tree.global, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.B.I"));
        CHECK(tree.exec.log.Count("BT", TestCall::EnterState) == 1);
    }
}

TEST(StateTreeExec_RequestTransition_DirectPriorityAndTargets) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 앞 처리기(잎 C 상태 전환)와 같은 우선순위면 앞 요청이 남는다. 높으면 덮는다.
    for (const Priority priority : {Priority::Normal, Priority::High}) {
        RequestTree tree(priority == Priority::Normal ? 1010 : 1011);
        REQUIRE(tree.ready);
        REQUIRE(!tree.exec.Goto(tree.c, Trigger::OnTick, tree.x).IsNull());
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions, priority);
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running,
                     priority == Priority::Normal ? "Root.X" : "Root.B.I"));
    }

    // 뒤 처리기(B 상태 전환)의 더 높은 우선순위가 요청을 덮는다.
    {
        RequestTree tree(1012);
        REQUIRE(tree.ready);
        REQUIRE(!tree.exec.Goto(tree.b, Trigger::OnTick, tree.i, Priority::High).IsNull());
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "X", 1, Status::Running, "Root.B.I"));
    }

    // 완료 handle 대상은 tree를 끝낸다.
    {
        RequestTree tree(1013);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "Succeeded", 1, Status::Succeeded, ""));
    }

    {
        RequestTree tree(1014);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "Failed", 1, Status::Failed, ""));
    }

    // None 대상은 더 낮은 전환을 가리기만 한다.
    {
        RequestTree tree(1015);
        REQUIRE(tree.ready);
        REQUIRE(!tree.exec.Goto(tree.c, Trigger::OnTick, tree.x, Priority::Low).IsNull());
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        CHECK(RunsTo(tree.exec, tree.target, "", 2, Status::Running, "Root.B.C"));
        CHECK(tree.exec.log.Count("CT", TestCall::ExitState) == 0);
    }
}

TEST(StateTreeExec_RequestTransition_QueueSource) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 끝난 B 아래로 가는 요청은 소스가 뿌리면 성공하고(B를 새로 고름) 소스가 C면 실패한다.
    // 바깥 문맥 요청은 소스가 뿌리다.
    {
        RequestTree tree(1020);
        REQUIRE(tree.ready);
        tree.exec.Get<ProbeTask>(tree.bt)->tickResult = Status::Succeeded;
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            run.context.RequestTransition(StateNamed(*templ, "I"));
            tree.exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.ActiveIs("Root.B.I"));
            CHECK(tree.exec.log.Count("BT", TestCall::EnterState) == 1);
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
    }

    // 콜백(C의 Tick) 안 요청은 소스가 C다 — 실패하고 뿌리 되돌림이 B·C를 새로 고른다.
    // 콜백 안에서 새로 만든 문맥의 요청은 마커가 없어 소스가 뿌리다.
    for (const bool fresh : {false, true}) {
        RequestTree tree(fresh ? 1022 : 1021);
        REQUIRE(tree.ready);
        tree.exec.Get<ProbeTask>(tree.bt)->tickResult = Status::Succeeded;
        tree.Requester(tree.ct, ProbeStopPoint::Tick)->freshContext = fresh;
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running,
                     fresh ? "Root.B.I" : "Root.B.C"));
        CHECK(tree.exec.log.Count("IT", TestCall::EnterState) == (fresh ? 1u : 0u));
    }

    // 가운데 상태 B의 Tick 요청은 소스가 B다(잎 C가 아니다) — 끝난 B 자신이 소스라 B를 새로 골라
    // 성공한다.
    {
        RequestTree tree(1023);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::Tick)->tickResult = Status::Succeeded;
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.B.I"));
        CHECK(tree.exec.log.Count("BT", TestCall::EnterState) == 1);
    }
}

TEST(StateTreeExec_RequestTransition_QueueConsumption) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 들어가기 콜백의 요청은 같은 Tick의 다음 판정 반복에서 처리된다(들어가기가 끝나 반복이 돈다).
    {
        ExecScene exec(1030);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle s = exec.Child(root, "S");
        const ObjectHandle x = exec.Child(root, "X");
        const ObjectHandle st = exec.Task(s, "ST");
        REQUIRE(!exec.Task(a, "AT").IsNull() && !st.IsNull() && !exec.Task(x, "XT").IsNull());
        REQUIRE(!exec.Goto(a, Trigger::OnTick, s).IsNull());
        StateTreeStateHandle target;
        ProbeTask* probe = exec.Get<ProbeTask>(st);
        probe->enterResult = Status::Succeeded;
        probe->requestIn = ProbeStopPoint::EnterState;
        probe->requestTarget = &target;
        CHECK(RunsTo(exec, target, "X", 1, Status::Running, "Root.X"));
        CHECK(CallsAre(exec.log, "AT.Exit+ ST.Enter+ ST.Exit+ XT.Enter+", EnterExit));
    }

    // 나가는 상태의 ExitState 요청은 소비 때 소스가 빠져 무시된다. Changed로 다시 들어가 새 id가
    // 된 같은 상태도 빠진 것이다.
    for (const bool reenter : {false, true}) {
        ExecScene exec(reenter ? 1032 : 1031);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle other = exec.Child(root, "O");
        const ObjectHandle x = exec.Child(root, "X");
        const ObjectHandle at = exec.Task(a, "AT");
        REQUIRE(!at.IsNull() && !exec.Task(other, "OT").IsNull() && !exec.Task(x, "XT").IsNull());
        const ObjectHandle back = exec.Goto(a, Trigger::OnTick, reenter ? a : other);
        REQUIRE(!back.IsNull());
        exec.Get<StateTreeTransition>(back)->reactivateTargetState =
            StateTreeTransitionChangeTypeRules::ForceChanged;
        StateTreeStateHandle target;
        ProbeTask* probe = exec.Get<ProbeTask>(at);
        probe->requestIn = ProbeStopPoint::ExitState;
        probe->requestTarget = &target;
        CHECK(RunsTo(exec, target, "X", 2, Status::Running, reenter ? "Root.A" : "Root.O"));
        CHECK(exec.log.Count("XT", TestCall::EnterState) == 0);
        CHECK(exec.log.Count("AT", TestCall::ExitState) == (reenter ? 2u : 1u));
    }

    // 대기열은 전환 처리기 앞에서 소비한다 — 같은 우선순위의 C→X 전환보다 앞이라 요청이 남는다.
    {
        RequestTree tree(1033);
        REQUIRE(tree.ready);
        REQUIRE(!tree.exec.Goto(tree.c, Trigger::OnTick, tree.x).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            run.context.RequestTransition(StateNamed(*templ, "I"));
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.ActiveIs("Root.B.I"));
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
    }

    // 소비 중 선택 condition이 새 문맥으로 넣은 요청은 버리지 않고 다음 판정에서 처리한다(SRD40).
    {
        ExecScene exec(1034);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle s = exec.Child(root, "S");
        const ObjectHandle x = exec.Child(root, "X");
        const ObjectHandle guard = exec.EnterCondition(s, "SC", true);
        REQUIRE(!exec.Task(a, "AT").IsNull() && !exec.Task(s, "ST").IsNull() &&
                !exec.Task(x, "XT").IsNull() && !guard.IsNull());
        StateTreeStateHandle target;
        ProbeCondition* condition = exec.Get<ProbeCondition>(guard);
        condition->requestInTest = true;
        condition->requestFresh = true;
        condition->requestTarget = &target;
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        target = StateNamed(*templ, "X");
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            run.context.RequestTransition(StateNamed(*templ, "S"));
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.ActiveIs("Root.S"));
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(run.ActiveIs("Root.X"));
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
        CHECK(logs.Count(LogLevel::Error, ConditionRequestError) == 0);
    }
}

TEST(StateTreeExec_RequestTransition_Fallback) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 대상 S의 enter condition이 거짓이면 fallback NextSelectableSibling이 다음 형제 T를 고른다.
    // 바로 처리(TriggerTransitions)와 대기열(Tick) 둘 다 fallback을 넘긴다. None이면 그대로다.
    uint64 id = 1060;
    for (const bool direct : {true, false}) {
        for (const bool sibling : {true, false}) {
            ExecScene exec(id++);
            REQUIRE(exec.scene.registered);
            const ObjectHandle root = exec.Root("Root");
            const ObjectHandle a = exec.Child(root, "A");
            const ObjectHandle s = exec.Child(root, "S");
            const ObjectHandle t = exec.Child(root, "T");
            const ObjectHandle at = exec.Task(a, "AT");
            REQUIRE(!at.IsNull() && !exec.Task(s, "ST").IsNull() && !exec.Task(t, "TT").IsNull() &&
                    !exec.EnterCondition(s, "SC", false).IsNull());
            StateTreeStateHandle target;
            ProbeTask* probe = exec.Get<ProbeTask>(at);
            probe->requestIn = direct ? ProbeStopPoint::TriggerTransitions : ProbeStopPoint::Tick;
            probe->shouldAffectTransitions = direct;
            probe->requestTarget = &target;
            probe->requestFallback = sibling ? StateTreeSelectionFallback::NextSelectableSibling
                                             : StateTreeSelectionFallback::None;
            CHECK(RunsTo(exec, target, "S", 1, Status::Running, sibling ? "Root.T" : "Root.A"));
            CHECK(exec.log.Count("ST", TestCall::EnterState) == 0);
        }
    }
}

TEST(StateTreeExec_RequestTransition_QueueOrderAndLimit) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    RequestTree tree(1040);
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    const StateTreeStateHandle x = StateNamed(*templ, "X");
    const StateTreeStateHandle i = StateNamed(*templ, "I");
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);

        // 같은 우선순위 두 요청은 먼저 넣은 것이다.
        REQUIRE(run.context.Start() == Status::Running);
        run.context.RequestTransition(x);
        run.context.RequestTransition(i);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.X"));

        // 여러 요청 중 높은 우선순위다(struct 인자 overload).
        REQUIRE(run.context.Start() == Status::Running);
        run.context.RequestTransition(x);
        StateTreeTransitionRequest high;
        high.targetState = i;
        high.priority = Priority::High;
        run.context.RequestTransition(high);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.B.I"));

        // 32개가 넘으면 Error 뒤 버린다 — 앞 32개가 남는다.
        REQUIRE(run.context.Start() == Status::Running);
        for (uint32 index = 0; index < StateTreeMaxPendingTransitionRequests; ++index) {
            run.context.RequestTransition(x);
        }

        CHECK(logs.Count(LogLevel::Error, QueueFullError) == 0);
        run.context.RequestTransition(i, Priority::Critical);
        CHECK(logs.Count(LogLevel::Error, QueueFullError) == 1);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.X"));

        // 소비한 대기열은 비었다 — 다음 Tick은 그대로다.
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.X"));

        // Stop·Start는 대기열을 비운다(Running 중 Start는 먼저 Stop한다).
        REQUIRE(run.context.Start() == Status::Running);
        run.context.RequestTransition(x);
        static_cast<void>(run.context.Stop());
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.B.C"));
        run.context.RequestTransition(x);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.B.C"));
        static_cast<void>(run.context.Stop());
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_RequestTransition_Rejected) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 상태 처리기 전환 condition 안의 바로 처리 요청은 Error 뒤 무시한다(SRD37).
    {
        RequestTree tree(1050);
        REQUIRE(tree.ready);
        const ObjectHandle toX = tree.exec.Goto(tree.b, Trigger::OnTick, tree.x);
        const ObjectHandle condition = tree.exec.TransitionCondition(toX, "Q", true);
        REQUIRE(!condition.IsNull());
        tree.exec.Get<ProbeCondition>(condition)->requestInTest = true;
        tree.exec.Get<ProbeCondition>(condition)->requestTarget = &tree.target;
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.X"));
        CHECK(logs.Count(LogLevel::Error, ConditionRequestError) == 1);
    }

    // 판정 안 선택의 enter condition도 같다.
    {
        RequestTree tree(1051);
        REQUIRE(tree.ready);
        REQUIRE(!tree.exec.Goto(tree.b, Trigger::OnTick, tree.x).IsNull());
        const ObjectHandle condition = tree.exec.EnterCondition(tree.x, "Q", true);
        REQUIRE(!condition.IsNull());
        tree.exec.Get<ProbeCondition>(condition)->requestInTest = true;
        tree.exec.Get<ProbeCondition>(condition)->requestTarget = &tree.target;
        CHECK(RunsTo(tree.exec, tree.target, "I", 1, Status::Running, "Root.X"));
        CHECK(logs.Count(LogLevel::Error, ConditionRequestError) == 2);
    }

    // Start의 전역 task 들어가기·처음 선택 condition은 frame이 활성 목록에 오르기 전이다.
    {
        RequestTree tree(1052);
        REQUIRE(tree.ready);
        tree.Requester(tree.global, ProbeStopPoint::EnterState);
        const ObjectHandle condition = tree.exec.EnterCondition(tree.b, "Q", true);
        REQUIRE(!condition.IsNull());
        tree.exec.Get<ProbeCondition>(condition)->requestInTest = true;
        tree.exec.Get<ProbeCondition>(condition)->requestTarget = &tree.target;
        CHECK(RunsTo(tree.exec, tree.target, "X", 1, Status::Running, "Root.B.C"));
        CHECK(logs.Count(LogLevel::Warning, NoFrameWarning) == 2);
        CHECK(tree.exec.log.Count("XT", TestCall::EnterState) == 0);
    }

    // 같은 뿌리 재선택의 전역 재시작(Sustained 들어가기)은 활성 상태가 없는 동안이다.
    {
        ExecScene exec(1053);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle rt = exec.Task(root, "RT");
        const ObjectHandle gt = exec.Task(ObjectHandle{}, "GT");
        REQUIRE(!rt.IsNull() && !gt.IsNull());
        exec.Get<ProbeTask>(rt)->tickResult = Status::Succeeded;
        StateTreeStateHandle target;
        exec.Get<ProbeTask>(gt)->requestIn = ProbeStopPoint::EnterState;
        exec.Get<ProbeTask>(gt)->requestTarget = &target;
        CHECK(RunsTo(exec, target, "Root", 1, Status::Running, "Root"));
        CHECK(exec.log.Find("GT", TestCall::EnterState).changeType ==
              StateTreeStateChangeType::Sustained);
        CHECK(logs.Count(LogLevel::Warning, NoFrameWarning) == 3);
        CHECK(logs.Count(LogLevel::Warning, NoActiveWarning) == 1);
    }

    // Tick이 완료로 끝낸 뒤 요청은 frame 없음이다.
    {
        RequestTree tree(1054);
        REQUIRE(tree.ready);
        tree.Requester(tree.bt, ProbeStopPoint::TriggerTransitions);
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        tree.target = StateTreeStateHandle::Succeeded();
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            REQUIRE(run.context.Tick(0.1f) == Status::Succeeded);
            run.context.RequestTransition(StateNamed(*templ, "X"));
            CHECK(logs.Count(LogLevel::Warning, NoFrameWarning) == 4);
            CHECK(run.context.Tick(0.1f) == Status::Succeeded);
        }

        CHECK(allocator.live == 0);
    }
}

} // namespace state_tree_exec_request_transition_tests_file

} // namespace rocks::test
