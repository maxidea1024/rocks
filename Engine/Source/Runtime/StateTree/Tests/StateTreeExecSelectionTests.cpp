#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 4.14절, SR1b): 상태 선택 — 자식 순서·TryEnterState·
// 선택 방식 None·꺼진 상태, enter condition과 선행 검사 마커, 공통 조상, 완료된 소스 조상, Changed·
// Sustained와 reselect 마커, ForceChanged·ForceSustained,
// TryFollowTransitions(우선순위·루프·되돌림).
namespace rocks::test {

namespace state_tree_exec_selection_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Behavior = StateTreeStateSelectionBehavior;
using Priority = StateTreeTransitionPriority;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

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

// state 선택 방식을 둔다.
void Select(ExecScene& exec, ObjectHandle state, Behavior behavior) noexcept {
    exec.Get<StateTreeState>(state)->selectionBehavior = behavior;
}

} // namespace

TEST(StateTreeExec_Selection_Children) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 자식 순서대로 첫 성공: enter condition 거짓·꺼짐·선택 방식 None 자식은 건너뛴다.
    {
        ExecScene exec(300);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle refused = exec.Child(root, "Refused");
        const ObjectHandle disabled = exec.Child(root, "Disabled");
        const ObjectHandle none = exec.Child(root, "None");
        const ObjectHandle chosen = exec.Child(root, "Chosen");
        REQUIRE(!exec.Child(root, "Later").IsNull());
        REQUIRE(!exec.EnterCondition(refused, "C", false).IsNull());
        exec.Get<StateTreeState>(disabled)->enabled = false;
        Select(exec, none, Behavior::None);
        REQUIRE(!exec.Task(disabled, "DT").IsNull());
        REQUIRE(!exec.Task(chosen, "CT").IsNull());
        CHECK(RunsTo(exec, 0, "Root.Chosen"));
        CHECK(exec.log.Count("DT", TestCall::EnterState) == 0);
        CHECK(exec.log.Count("C", TestCall::TestCondition) == 1);
    }

    // 자식이 없으면 자기 자신, TryEnterState는 자식으로 내려가지 않는다.
    {
        ExecScene exec(301);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        REQUIRE(!exec.Child(a, "A1").IsNull());
        Select(exec, a, Behavior::TryEnterState);
        CHECK(RunsTo(exec, 0, "Root.A"));
    }

    // 모든 자식이 거부하면 부모도 고르지 않는다 — 시작 실패.
    {
        ExecScene exec(302);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        REQUIRE(!exec.EnterCondition(a, "C", false).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            CHECK(run.context.Start() == Status::Failed);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_Selection_Prerequisites) {
    // 자식으로 바로 가는 전환은 checkPrerequisitesWhenActivatingChildDirectly이면 조상 enter
    // condition을 검사한다. 공통 조상은 다시 검사하지 않는다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    for (const bool check : {true, false}) {
        ExecScene exec(check ? 310 : 311);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle start = exec.Child(root, "S");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle a1 = exec.Child(a, "A1");
        REQUIRE(!exec.EnterCondition(root, "RootC", true).IsNull());
        REQUIRE(!exec.EnterCondition(a, "AC", false).IsNull());
        REQUIRE(!exec.Task(start, "ST").IsNull());
        REQUIRE(!exec.Goto(start, Trigger::OnTick, a1).IsNull());
        exec.Get<StateTreeState>(a)->checkPrerequisitesWhenActivatingChildDirectly = check;
        CHECK(RunsTo(exec, 1, check ? "Root.S" : "Root.A.A1"));
        CHECK(exec.log.Count("RootC", TestCall::TestCondition) == 1);
        CHECK(exec.log.Count("AC", TestCall::TestCondition) == (check ? 1u : 0u));
    }
}

TEST(StateTreeExec_Selection_CompletedSourceAncestor) {
    // 완료된 상태 아래의 소스에서 낸 전환은 그 완료 상태를 그대로 두는 선택이면 실패한다
    // (CompletedStateBeforeTransitionSourceFailsTransition). 뒤의 뿌리 되돌림이 A를 새로 고른다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(320);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle a1 = exec.Child(a, "A1");
    const ObjectHandle a2 = exec.Child(a, "A2");
    const ObjectHandle at = exec.Task(a, "AT");
    REQUIRE(!exec.Task(a1, "A1T").IsNull());
    REQUIRE(!exec.Task(a2, "A2T").IsNull());
    REQUIRE(!at.IsNull());
    exec.Get<ProbeTask>(at)->tickResult = Status::Succeeded;
    REQUIRE(!exec.Goto(a1, Trigger::OnTick, a2).IsNull());
    CHECK(RunsTo(exec, 1, "Root.A.A1"));
    CHECK(exec.log.Count("A2T", TestCall::EnterState) == 0);
    CHECK(exec.log.Count("AT", TestCall::EnterState) == 2);

    // 완료된 전환 소스 자신은 새 상태로 다시 들어간다(CompletedTransitionStatesCreateNewStates):
    // A의 완료 전환이 자식 A2로 가면 A도 Changed로 나갔다 들어간다.
    ExecScene own(321);
    REQUIRE(own.scene.registered);
    const ObjectHandle ownRoot = own.Root("Root");
    const ObjectHandle ownA = own.Child(ownRoot, "A");
    const ObjectHandle ownA1 = own.Child(ownA, "A1");
    const ObjectHandle ownA2 = own.Child(ownA, "A2");
    const ObjectHandle ownAt = own.Task(ownA, "AT");
    REQUIRE(!ownAt.IsNull() && !own.Task(ownA1, "A1T").IsNull() &&
            !own.Task(ownA2, "A2T").IsNull());
    own.Get<ProbeTask>(ownAt)->tickResult = Status::Succeeded;
    REQUIRE(!own.Goto(ownA, Trigger::OnStateSucceeded, ownA2).IsNull());
    CHECK(RunsTo(own, 1, "Root.A.A2"));
    CHECK(CallsAre(
        own.log, "AT.Enter+ A1T.Enter+ A1T.Exit+ AT.Exit+ AT.Enter+ A2T.Enter+ A2T.Exit+ AT.Exit+",
        EnterExit));
}

TEST(StateTreeExec_Selection_ChangeTypes) {
    // 활성 상태 A로 가는 전환(A1에서): Default·ForceSustained는 A·A1을 Sustained로, ForceChanged는
    // Changed로 다시 들어간다. reselect 거짓 task는 Sustained 때 부르지 않는다. 대상 위 조상은 영향
    // 없다.
    struct Case {
        StateTreeTransitionChangeTypeRules rule;
        bool reselect;
        const char* calls;
    };

    const Case cases[] = {
        {StateTreeTransitionChangeTypeRules::Default, true,
         "A1T.Exit= AT.Exit= AT.Enter= A1T.Enter="},
        {StateTreeTransitionChangeTypeRules::Default, false, "A1T.Exit= A1T.Enter="},
        {StateTreeTransitionChangeTypeRules::ForceSustained, true,
         "A1T.Exit= AT.Exit= AT.Enter= A1T.Enter="},
        {StateTreeTransitionChangeTypeRules::ForceChanged, true,
         "A1T.Exit+ AT.Exit+ AT.Enter+ A1T.Enter+"},
        {StateTreeTransitionChangeTypeRules::ForceChanged, false,
         "A1T.Exit+ AT.Exit+ AT.Enter+ A1T.Enter+"},
    };
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    uint64 id = 330;
    for (const Case& item : cases) {
        ExecScene exec(id++);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle a1 = exec.Child(a, "A1");
        REQUIRE(!exec.Task(root, "RT").IsNull());
        const ObjectHandle at = exec.Task(a, "AT");
        REQUIRE(!at.IsNull() && !exec.Task(a1, "A1T").IsNull());
        exec.Get<ProbeTask>(at)->shouldStateChangeOnReselect = item.reselect;
        const ObjectHandle toA = exec.Goto(a1, Trigger::OnTick, a);
        REQUIRE(!toA.IsNull());
        exec.Get<StateTreeTransition>(toA)->reactivateTargetState = item.rule;
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(CallsAre(exec.log, item.calls, EnterExit));
            CHECK(run.ActiveIs("Root.A.A1"));
            CHECK(run.context.Stop() == Status::Stopped);
        }

        CHECK(allocator.live == 0);
    }

    // 끝난 활성 상태 A 자신의 A → A 전환: 완료된 소스는 새 상태라 Default·ForceSustained 모두
    // Changed다(ForceSustained는 Default 규칙에서 Sustained를 강제하지 않는다).
    uint64 completedId = 336;
    for (const StateTreeTransitionChangeTypeRules rule :
         {StateTreeTransitionChangeTypeRules::Default,
          StateTreeTransitionChangeTypeRules::ForceSustained}) {
        ExecScene exec(completedId++);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle a1 = exec.Child(a, "A1");
        const ObjectHandle at = exec.Task(a, "AT");
        REQUIRE(!at.IsNull() && !exec.Task(a1, "A1T").IsNull());
        exec.Get<ProbeTask>(at)->tickResult = Status::Succeeded;
        const ObjectHandle toA = exec.Goto(a, Trigger::OnTick, a);
        REQUIRE(!toA.IsNull());
        exec.Get<StateTreeTransition>(toA)->reactivateTargetState = rule;
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(CallsAre(exec.log, "A1T.Exit+ AT.Exit+ AT.Enter+ A1T.Enter+", EnterExit));
            CHECK(run.ActiveIs("Root.A.A1"));
            CHECK(run.context.Stop() == Status::Stopped);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_Selection_FollowTransitions) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // F(TryFollowTransitions): 참인 전환 중 우선순위가 높은 것이 이긴다. 거짓 condition·완료 계열
    // trigger 전환은 보지 않는다.
    {
        ExecScene exec(340);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle f = exec.Child(root, "F");
        const ObjectHandle low = exec.Child(root, "Low");
        const ObjectHandle high = exec.Child(root, "High");
        const ObjectHandle refused = exec.Child(root, "Refused");
        const ObjectHandle done = exec.Child(root, "Done");
        Select(exec, f, Behavior::TryFollowTransitions);
        REQUIRE(!exec.Goto(f, Trigger::OnStateCompleted, done).IsNull());
        REQUIRE(!exec.Goto(f, Trigger::OnTick, low, Priority::Low).IsNull());
        const ObjectHandle toRefused = exec.Goto(f, Trigger::OnTick, refused, Priority::Critical);
        REQUIRE(!exec.TransitionCondition(toRefused, "No", false).IsNull());
        REQUIRE(!exec.Goto(f, Trigger::OnTick, high, Priority::High).IsNull());
        REQUIRE(!exec.Task(high, "HT").IsNull());
        REQUIRE(!exec.Task(low, "LT").IsNull());
        CHECK(RunsTo(exec, 0, "Root.High"));
        CHECK(exec.log.Count("LT", TestCall::EnterState) == 0);
    }

    // 고른 곳이 실패하면(대상 enter condition 거짓) 그 시도를 되돌리고 다음 전환을 본다.
    {
        ExecScene exec(341);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle f = exec.Child(root, "F");
        const ObjectHandle refused = exec.Child(root, "Refused");
        const ObjectHandle next = exec.Child(root, "Next");
        Select(exec, f, Behavior::TryFollowTransitions);
        REQUIRE(!exec.EnterCondition(refused, "No", false).IsNull());
        REQUIRE(!exec.Goto(f, Trigger::OnTick, refused).IsNull());
        REQUIRE(!exec.Goto(f, Trigger::OnTick, next).IsNull());
        CHECK(RunsTo(exec, 0, "Root.Next"));
    }

    // 따라간 곳이 다시 F로 오면 루프다: Warning 뒤 그 전환을 건너뛴다.
    {
        ExecScene exec(342);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle f = exec.Child(root, "F");
        const ObjectHandle g = exec.Child(root, "G");
        const ObjectHandle end = exec.Child(root, "End");
        Select(exec, f, Behavior::TryFollowTransitions);
        Select(exec, g, Behavior::TryFollowTransitions);
        REQUIRE(!exec.Goto(f, Trigger::OnTick, g).IsNull());
        REQUIRE(!exec.Goto(g, Trigger::OnTick, f, Priority::High).IsNull());
        REQUIRE(!exec.Goto(g, Trigger::OnTick, end).IsNull());
        CHECK(RunsTo(exec, 0, "Root.End"));
        CHECK(logs.Count(LogLevel::Warning,
                         "State Tree ({Asset}) loop detected when trying to select state "
                         "'{Target}' from '{State}'. Prior states: {Path}.") == 1);
    }

    // 따라가기 사슬은 16 상태까지다: F0 → … → F16은 F16을 펼치지 못해 F0 시도가 실패하고(Warning),
    // F1부터의 사슬(16 상태)은 End에 닿는다.
    {
        constexpr uint32 Chain = 17;
        ExecScene exec(344);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        ObjectHandle chain[Chain];
        for (uint32 index = 0; index < Chain; ++index) {
            char storage[16];
            FixedStringBuilder name{Span<char>(storage)};
            name.AppendFormat("F{}", index);
            chain[index] = exec.Child(root, name.View());
            REQUIRE(!chain[index].IsNull());
            Select(exec, chain[index], Behavior::TryFollowTransitions);
        }

        const ObjectHandle end = exec.Child(root, "End");
        for (uint32 index = 0; index + 1 < Chain; ++index) {
            REQUIRE(!exec.Goto(chain[index], Trigger::OnTick, chain[index + 1]).IsNull());
        }

        REQUIRE(!exec.Goto(chain[Chain - 1], Trigger::OnTick, end).IsNull());
        CHECK(RunsTo(exec, 0, "Root.End"));
        CHECK(logs.Count(LogLevel::Warning, "State Tree ({Asset}) follow transitions from "
                                            "'{State}' are nested deeper than {Limit}.") == 1);
    }

    // 같은 우선순위의 뒤 전환은 앞 결과를 바꾸지 않는다.
    {
        ExecScene exec(345);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle f = exec.Child(root, "F");
        const ObjectHandle x = exec.Child(root, "X");
        const ObjectHandle y = exec.Child(root, "Y");
        Select(exec, f, Behavior::TryFollowTransitions);
        REQUIRE(!exec.Goto(f, Trigger::OnTick, x).IsNull());
        REQUIRE(!exec.Goto(f, Trigger::OnTick, y).IsNull());
        CHECK(RunsTo(exec, 0, "Root.X"));
    }

    // 참인 전환이 없으면 F를 고르지 못한다 — 다음 형제로 간다.
    {
        ExecScene exec(343);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle f = exec.Child(root, "F");
        const ObjectHandle target = exec.Child(root, "Target");
        REQUIRE(!exec.Child(root, "Other").IsNull());
        Select(exec, f, Behavior::TryFollowTransitions);
        const ObjectHandle toTarget = exec.Goto(f, Trigger::OnTick, target);
        REQUIRE(!exec.TransitionCondition(toTarget, "No", false).IsNull());
        CHECK(RunsTo(exec, 0, "Root.Target"));
    }
}

} // namespace state_tree_exec_selection_tests_file

} // namespace rocks::test
