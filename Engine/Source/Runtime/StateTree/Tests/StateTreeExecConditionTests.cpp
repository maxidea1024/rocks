#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 4.14절, SR1b): condition 식(들여쓰기·And·Or·마지막
// 항 들여쓰기 — LastConditionWithIndent), 단락 평가 없음, Forced 값, 평가 범위 instance가 평가마다
// 기본값·복사 실패면 거짓, 상태 변화 event(Enter·Exit·StateCompleted, reselect 마커), template 실행
// 마커(4.13절).
namespace rocks::test {

namespace state_tree_exec_condition_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_exec_test::MakeAllocating;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Operand = StateTreeExpressionOperand;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// 식 항 하나다.
struct Term {
    bool value;
    Operand operand;
    uint8 indent;
};

// 식 하나와 기대 결과다.
struct Expression {
    Term terms[5];
    uint32 count;
    bool expected;
};

// S → T 전환에 terms 식을 붙인 트리로 한 Tick 뒤 T에 갔는지(식 값)를 돌려준다. 모든 항이
// 평가됐는지도 본다.
bool Evaluates(uint64 id, const Expression& expression, bool& allTested) noexcept {
    ExecScene exec(id);
    if (!exec.scene.registered) {
        return false;
    }

    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle start = exec.Child(root, "S");
    const ObjectHandle target = exec.Child(root, "T");
    if (exec.Task(start, "ST").IsNull()) {
        return false;
    }

    const ObjectHandle transition = exec.Goto(start, Trigger::OnTick, target);
    for (uint32 index = 0; index < expression.count; ++index) {
        const Term& term = expression.terms[index];
        const ObjectHandle condition = exec.TransitionCondition(transition, "C", term.value);
        ProbeCondition* data = exec.Get<ProbeCondition>(condition);
        if (data == nullptr) {
            return false;
        }

        data->expressionOperand = term.operand;
        data->expressionIndent = term.indent;
    }

    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    if (templ.Get() == nullptr) {
        return false;
    }

    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    bool moved = false;
    {
        ExecRun run(templ, allocator);
        if (!run.ready || run.context.Start() != Status::Running) {
            return false;
        }

        static_cast<void>(run.context.Tick(0.1f));
        moved = run.ActiveIs("Root.T");
        static_cast<void>(run.context.Stop());
    }

    allTested = exec.log.Count("C", TestCall::TestCondition) == expression.count;
    return moved == expression.expected && allocator.live == 0;
}

// name 노드의 template 번호다(없으면 NodeCount).
usize NodeIndex(const StateTreeTemplate& templ, StringView name) noexcept {
    for (usize index = 0; index < templ.NodeCount(); ++index) {
        if (templ.Node(index).NodeName() == name) {
            return index;
        }
    }

    return templ.NodeCount();
}

// name 상태다(없으면 nullptr).
const StateTreeCompactState* FindState(const StateTreeTemplate& templ, StringView name) noexcept {
    for (uint32 index = 0; index < templ.States().Size(); ++index) {
        if (templ.StateName(StateTreeStateHandle{static_cast<uint16>(index)}) == name) {
            return &templ.States()[index];
        }
    }

    return nullptr;
}

} // namespace

TEST(StateTreeExec_Conditions_Expression) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    const Expression expressions[] = {
        {{{true, Operand::And, 0}}, 1, true},
        {{{false, Operand::And, 0}}, 1, false},
        {{{true, Operand::And, 0}, {false, Operand::And, 0}}, 2, false},
        {{{true, Operand::And, 0}, {false, Operand::Or, 0}}, 2, true},
        // 단락 없음: 앞이 거짓이어도 뒤를 평가한다.
        {{{false, Operand::And, 0}, {true, Operand::And, 0}}, 2, false},
        {{{true, Operand::And, 0}, {true, Operand::Or, 0}}, 2, true},
        // 들여쓴 항은 앞 항과 묶인다(UE). 들여쓰기 없음: (T or T) and F = F. 셋째 들여쓰기: T or (T
        // and F) = T.
        {{{true, Operand::And, 0}, {true, Operand::Or, 0}, {false, Operand::And, 0}}, 3, false},
        {{{true, Operand::And, 0}, {true, Operand::Or, 0}, {false, Operand::And, 1}}, 3, true},
        // (F and T) or T = T, F and (T or T) = F.
        {{{false, Operand::And, 0}, {true, Operand::And, 0}, {true, Operand::Or, 0}}, 3, true},
        {{{false, Operand::And, 0}, {true, Operand::And, 0}, {true, Operand::Or, 1}}, 3, false},
        // 마지막 항 들여쓰기(LastConditionWithIndent).
        {{{true, Operand::And, 0}, {false, Operand::And, 1}}, 2, false},
        {{{false, Operand::And, 0}, {true, Operand::Or, 1}}, 2, true},
        // 깊은 들여쓰기(4 — 식 값 6칸을 다 쓴다).
        {{{false, Operand::And, 0}, {true, Operand::Or, 4}, {true, Operand::And, 2}}, 3, true},
        // 첫 항이 아닌 항을 4로 들여 묶음이 결과를 바꾼다(첫 항 들여쓰기는 컴파일이 0으로 둔다):
        // T or (T and F) = T(평평하면 F), F and (T or T) = F(평평하면 T).
        {{{true, Operand::And, 0}, {true, Operand::Or, 0}, {false, Operand::And, 4}}, 3, true},
        {{{false, Operand::And, 0}, {true, Operand::And, 0}, {true, Operand::Or, 4}}, 3, false},
        // 두 단계를 한 번에 여는 항: 건너뛴 단계의 연산은 앞 묶음을 닫을 때 Copy로 돌아가 있어야
        // 한다.
        // ((T and T) or F) and (F and T) = F(남은 Or를 쓰면 T).
        {{{true, Operand::And, 0},
          {true, Operand::And, 2},
          {false, Operand::Or, 2},
          {false, Operand::And, 0},
          {true, Operand::And, 2}},
         5,
         false},
    };
    uint64 id = 500;
    for (const Expression& expression : expressions) {
        bool allTested = false;
        CHECK(Evaluates(id++, expression, allTested));
        CHECK(allTested);
    }
}

TEST(StateTreeExec_Conditions_ForcedAndScopeInstances) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // Forced 값은 TestCondition을 부르지 않는다.
    for (const bool forcedTrue : {true, false}) {
        ExecScene exec(forcedTrue ? 520 : 521);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle start = exec.Child(root, "S");
        const ObjectHandle target = exec.Child(root, "T");
        REQUIRE(!exec.Task(start, "ST").IsNull());
        const ObjectHandle transition = exec.Goto(start, Trigger::OnTick, target);
        const ObjectHandle condition = exec.TransitionCondition(transition, "C", !forcedTrue);
        REQUIRE(!condition.IsNull());
        exec.Get<ProbeCondition>(condition)->evaluationMode =
            forcedTrue ? StateTreeConditionEvaluationMode::ForcedTrue
                       : StateTreeConditionEvaluationMode::ForcedFalse;
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            static_cast<void>(run.context.Tick(0.1f));
            CHECK(run.ActiveIs(forcedTrue ? "Root.T" : "Root.S"));
            CHECK(exec.log.Count("C", TestCall::TestCondition) == 0);
        }

        CHECK(allocator.live == 0);
    }

    // 평가 범위 instance는 평가마다 template 기본값이다(평가가 값을 바꿔도 다음 평가는 기본값).
    {
        constexpr int32 DefaultValue = 7;
        ExecScene exec(522);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle start = exec.Child(root, "S");
        const ObjectHandle target = exec.Child(root, "T");
        REQUIRE(!exec.Task(start, "ST").IsNull());
        const ObjectHandle transition = exec.Goto(start, Trigger::OnTick, target);
        const ObjectHandle first = exec.TransitionCondition(transition, "First", true);
        const ObjectHandle second = exec.TransitionCondition(transition, "Second", false);
        REQUIRE(!first.IsNull() && !second.IsNull());
        exec.Get<ProbeCondition>(first)->instance.value = DefaultValue;
        exec.Get<ProbeCondition>(second)->instance.value = DefaultValue + 1;
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            for (uint32 tick = 0; tick < 3; ++tick) {
                static_cast<void>(run.context.Tick(0.1f));
            }

            CHECK(run.ActiveIs("Root.S"));
            REQUIRE(exec.log.Count("First", TestCall::TestCondition) == 3);
            for (uint32 nth = 0; nth < 3; ++nth) {
                CHECK(exec.log.Find("First", TestCall::TestCondition, nth).value == DefaultValue);
                CHECK(exec.log.Find("Second", TestCall::TestCondition, nth).value ==
                      DefaultValue + 1);
            }
        }

        CHECK(allocator.live == 0);
    }

    // 평가 범위 instance 복사가 실패하면 condition을 부르지 않고 목록은 거짓이다. Error 뒤 미룬
    // Stop(Failed)가 tree를 멈춘다(SRD26). 참 condition이어도 전환하지 않는다.
    {
        ExecScene exec(523);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle start = exec.Child(root, "S");
        const ObjectHandle target = exec.Child(root, "T");
        REQUIRE(!exec.Task(start, "ST").IsNull() && !exec.Task(target, "TT").IsNull());
        const ObjectHandle transition = exec.Goto(start, Trigger::OnTick, target);
        REQUIRE(MakeAllocating(
            exec.Get<ProbeCondition>(exec.TransitionCondition(transition, "C", true))));
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            // Tick의 첫 할당이 condition instance 복사다.
            allocator.FailFrom(1);
            exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Failed);
            CHECK(CallsAre(exec.log, "ST.Tick ST.Exit+"));
            CHECK(exec.log.Find("ST", TestCall::ExitState).status == Status::Failed);
            CHECK(logs.Count(LogLevel::Error,
                             "State Tree ({Asset}) condition ({Node}) instance can't be made: "
                             "{Code}") == 1);
            allocator.FailFrom(0);
        }

        CHECK(allocator.live == 0);
    }
}

TEST(StateTreeExec_Conditions_StateChangeEvents) {
    // stateChangeEvents enter condition은 상태 들어가기·나가기·완료를 받는다. Sustained 때는
    // reselect 마커가 참일 때만 받는다. 평가 범위 instance는 호출 묶음마다 새로다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    for (const bool reselect : {true, false}) {
        ExecScene exec(reselect ? 530 : 531);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle a1 = exec.Child(a, "A1");
        const ObjectHandle at = exec.Task(a, "AT");
        REQUIRE(!at.IsNull() && !exec.Task(a1, "A1T").IsNull());
        const ObjectHandle watch = exec.EnterCondition(a, "W", true);
        REQUIRE(!watch.IsNull());
        exec.Get<ProbeCondition>(watch)->stateChangeEvents = true;
        exec.Get<ProbeCondition>(watch)->shouldStateChangeOnReselect = reselect;
        exec.Get<ProbeCondition>(watch)->instance.value = 3;
        REQUIRE(!exec.Goto(a1, Trigger::OnTick, a).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            CHECK(CallsAre(exec.log, "W.Test W.Enter+ AT.Enter+ A1T.Enter+",
                           Calls(TestCall::TestCondition, TestCall::EnterState)));
            CHECK(exec.log.Find("W", TestCall::EnterState).value == 3);

            // A1 → A(Sustained): enter condition은 대상이라 다시 평가된다.
            exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == Status::Running);
            CHECK(CallsAre(
                exec.log,
                reselect ? "W.Test A1T.Exit= AT.Exit= W.Exit= W.Enter= AT.Enter= A1T.Enter="
                         : "W.Test A1T.Exit= AT.Exit= AT.Enter= A1T.Enter=",
                Calls(TestCall::TestCondition, TestCall::EnterState, TestCall::ExitState)));

            // 멈춤은 Changed로 task 뒤에 condition이 나간다.
            exec.log.Clear();
            CHECK(run.context.Stop() == Status::Stopped);
            CHECK(CallsAre(exec.log, "A1T.Exit+ AT.Exit+ W.Exit+",
                           Calls(TestCall::EnterState, TestCall::ExitState)));
        }

        CHECK(allocator.live == 0);
    }

    // 상태 완료 event: task가 끝나면 task 역순 뒤 condition이 받는다.
    ExecScene exec(532);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle t1 = exec.Task(a, "T1");
    const ObjectHandle t2 = exec.Task(a, "T2");
    const ObjectHandle watch = exec.EnterCondition(a, "W", true);
    REQUIRE(!t1.IsNull() && !t2.IsNull() && !watch.IsNull());
    exec.Get<ProbeCondition>(watch)->stateChangeEvents = true;
    exec.Get<ProbeTask>(t1)->tickResult = Status::Failed;
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        exec.log.Clear();
        static_cast<void>(run.context.Tick(0.1f));
        CHECK(CallsAre(exec.log, "T2.Completed T1.Completed W.Completed",
                       Calls(TestCall::StateCompleted)));
        CHECK(exec.log.Find("W", TestCall::StateCompleted).status == Status::Failed);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_RuntimeFlags) {
    // 4.13절 마커: tick·전환 task, 일정 tick 요청, 전역 마커, 평가 범위 요구·offset·최대값.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(540);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle ticking = exec.Child(root, "Ticking");
    const ObjectHandle quiet = exec.Child(root, "Quiet");
    const ObjectHandle affecting = exec.Child(root, "Affecting");
    const ObjectHandle disabledOnly = exec.Child(root, "DisabledOnly");
    REQUIRE(!exec.Task(ticking, "Tick").IsNull());
    const ObjectHandle silent = exec.Task(quiet, "Silent");
    const ObjectHandle affect = exec.Task(affecting, "Affect");
    const ObjectHandle off = exec.Task(disabledOnly, "Off");
    REQUIRE(!silent.IsNull() && !affect.IsNull() && !off.IsNull());
    exec.Get<ProbeTask>(silent)->shouldCallTick = false;
    exec.Get<ProbeTask>(affect)->shouldCallTick = false;
    exec.Get<ProbeTask>(affect)->shouldAffectTransitions = true;
    exec.Get<ProbeTask>(off)->taskEnabled = false;
    const ObjectHandle global = exec.Task(ObjectHandle{}, "Global");
    REQUIRE(!global.IsNull());
    exec.Get<ProbeTask>(global)->shouldCallTick = false;
    exec.Get<ProbeTask>(global)->shouldAffectTransitions = true;
    REQUIRE(!exec.EnterCondition(quiet, "E1", true).IsNull());
    REQUIRE(!exec.EnterCondition(quiet, "E2", true).IsNull());
    const ObjectHandle transition = exec.Goto(ticking, Trigger::OnTick, quiet);
    REQUIRE(!exec.TransitionCondition(transition, "C1", true).IsNull());
    REQUIRE(!exec.TransitionCondition(transition, "C2", true).IsNull());
    REQUIRE(!exec.TransitionCondition(transition, "C3", true).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);

    const StateTreeCompactState* tickingState = FindState(*templ, "Ticking");
    const StateTreeCompactState* quietState = FindState(*templ, "Quiet");
    const StateTreeCompactState* affectingState = FindState(*templ, "Affecting");
    const StateTreeCompactState* disabledState = FindState(*templ, "DisabledOnly");
    REQUIRE(tickingState != nullptr && quietState != nullptr && affectingState != nullptr &&
            disabledState != nullptr);
    CHECK(tickingState->hasTickTasks && !tickingState->hasTransitionTasks &&
          tickingState->cachedRequestTick);
    CHECK(!quietState->hasTickTasks && !quietState->hasTransitionTasks &&
          !quietState->cachedRequestTick);
    CHECK(!affectingState->hasTickTasks && affectingState->hasTransitionTasks &&
          affectingState->cachedRequestTick);
    CHECK(!disabledState->hasTickTasks && !disabledState->hasTransitionTasks &&
          !disabledState->cachedRequestTick);
    CHECK(!templ->HasGlobalTickTasks() && templ->HasGlobalTransitionTasks() &&
          templ->CachedRequestGlobalTick());

    // ProbeCondition instance는 int32 둘(value·result — 8 byte, 정렬 4)이다: enter condition 둘은
    // 16, 전환 condition 셋은 24.
    constexpr uint32 InstanceBytes = sizeof(state_tree_fixture::TestTaskInstanceData);
    constexpr uint32 InstanceAlignment = alignof(state_tree_fixture::TestTaskInstanceData);
    CHECK(quietState->enterConditionScopeSize == 2 * InstanceBytes);
    CHECK(quietState->enterConditionScopeAlignment == InstanceAlignment);
    CHECK(tickingState->enterConditionScopeSize == 0);
    bool sawTransition = false;
    for (const StateTreeCompactTransition& compact : templ->Transitions()) {
        if (compact.conditionsNum == 3) {
            sawTransition = true;
            CHECK(compact.conditionScopeSize == 3 * InstanceBytes);
            CHECK(compact.conditionScopeAlignment == InstanceAlignment);
        }
    }

    CHECK(sawTransition);
    CHECK(templ->MaxEvaluationScopeSize() == 3 * InstanceBytes);
    CHECK(templ->MaxEvaluationScopeAlignment() == InstanceAlignment);
    const uint32 expectedOffsets[] = {0, InstanceBytes, 0, InstanceBytes, 2 * InstanceBytes};
    const StringView names[] = {"E1", "E2", "C1", "C2", "C3"};
    for (uint32 index = 0; index < 5; ++index) {
        const usize node = NodeIndex(*templ, names[index]);
        REQUIRE(node < templ->NodeCount());
        REQUIRE(templ->Node(node).Kind() == StateTreeNodeKind::Condition);
        const auto& condition = static_cast<const StateTreeRuntimeCondition&>(templ->Node(node));
        CHECK(condition.EvaluationScopeOffset() == expectedOffsets[index]);
    }
}

} // namespace state_tree_exec_condition_tests_file

} // namespace rocks::test
