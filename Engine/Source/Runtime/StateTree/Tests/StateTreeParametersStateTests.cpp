#include "StateTreeParameterTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeActiveStates.h>

// 상태 매개변수 실행 시험이다(Docs/Design/StateTree 8.6·8.8절, SR2c2): 선택 때의 임시 자리, 활성
// 자리와의 구분(유지·다시 만들기), 아직 없는 조상 task 소스, Tick 복사, 따라가기 선택. 할당 실패는
// StateTreeParametersFailureTests.cpp다.
namespace rocks::test {

namespace state_tree_parameters_state_tests_file {

namespace {

using namespace state_tree_parameter_test;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Behavior = StateTreeStateSelectionBehavior;
using Rules = StateTreeTransitionChangeTypeRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* ForcedFalseTemplate =
    "State Tree ({Asset}): Evaluation forced to false: source data cannot be accessed (e.g. "
    "enter conditions trying to access inactive parent state)";

// 전역 기본값, 바꾼 전역 값, 상태 매개변수의 에셋 기본값이다(서로 달라야 어디서 온 값인지 가린다).
constexpr int32 GlobalValue = 5;
constexpr int32 ChangedValue = 8;
constexpr int32 StateDefault = 2;

bool ChangeGlobals(ExecScene& exec, ExecRun& run, int32 value) noexcept {
    PropertyBag changed;
    return MakeValueBag(exec, value, changed) && run.context.SetGlobalParameters(changed).IsOk();
}

} // namespace

// 고르는 동안: enter condition이 복사된 새 값을 읽고, 자식 매개변수가 아직 활성이 아닌 부모의 임시
// 자리를 읽는다. 들어간 task는 그 값을 받는다.
TEST(StateTreeParameters_StateSelection) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const Guid globals = AddGlobals(exec, GlobalValue);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle child = exec.Child(root, "A");
    const Guid rootParameters = AddParameters(exec, root, StateDefault);
    const Guid childParameters = AddParameters(exec, child, StateDefault);
    REQUIRE(globals != Guid{} && rootParameters != Guid{} && childParameters != Guid{});
    const ObjectHandle rootCondition = exec.EnterCondition(root, "RC", true);
    const ObjectHandle childCondition = exec.EnterCondition(child, "AC", true);
    const ObjectHandle rootTask = exec.Task(root, "RT");
    const ObjectHandle childTask = exec.Task(child, "AT");
    REQUIRE(FeedParameters(exec, globals, rootParameters));
    REQUIRE(FeedParameters(exec, rootParameters, childParameters));
    REQUIRE(FeedNode(exec, rootParameters, IdOf<ProbeCondition>(exec, rootCondition)));
    REQUIRE(FeedNode(exec, childParameters, IdOf<ProbeCondition>(exec, childCondition)));
    REQUIRE(FeedNode(exec, rootParameters, IdOf<ProbeTask>(exec, rootTask)));
    REQUIRE(FeedNode(exec, childParameters, IdOf<ProbeTask>(exec, childTask)));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecRun run(templ, exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(exec.log.Find("RC", TestCall::TestCondition).value == GlobalValue);
    CHECK(exec.log.Find("AC", TestCall::TestCondition).value == GlobalValue);
    CHECK(exec.log.Find("RT", TestCall::EnterState).value == GlobalValue);
    CHECK(exec.log.Find("AT", TestCall::EnterState).value == GlobalValue);
    CHECK(ActiveValue(run, "Root") == GlobalValue && ActiveValue(run, "A") == GlobalValue);
    CHECK(logs.Count(LogLevel::Warning, ForcedFalseTemplate) == 0);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 거부된 후보의 임시 자리는 다음 후보에도 다음 선택에도 쓰이지 않는다. binding이 없는 상태는 에셋
// 기본값을 갖는다.
TEST(StateTreeParameters_StateFailedCandidate) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const Guid globals = AddGlobals(exec, GlobalValue);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle refused = exec.Child(root, "A");
    const ObjectHandle chosen = exec.Child(root, "B");
    const Guid refusedParameters = AddParameters(exec, refused, StateDefault);
    const Guid chosenParameters = AddParameters(exec, chosen, StateDefault);
    REQUIRE(globals != Guid{} && refusedParameters != Guid{} && chosenParameters != Guid{});
    bool allowed = false;
    const ObjectHandle condition = exec.EnterCondition(refused, "C", false);
    REQUIRE(!condition.IsNull());
    exec.Get<ProbeCondition>(condition)->resultSource = &allowed;
    REQUIRE(FeedParameters(exec, globals, refusedParameters));
    REQUIRE(FeedNode(exec, refusedParameters, IdOf<ProbeCondition>(exec, condition)));
    REQUIRE(FeedNode(exec, refusedParameters, IdOf<ProbeTask>(exec, exec.Task(refused, "AT"))));
    REQUIRE(FeedNode(exec, chosenParameters, IdOf<ProbeTask>(exec, exec.Task(chosen, "BT"))));
    REQUIRE(!exec.Goto(chosen, Trigger::OnTick, refused).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(exec.log.Find("C", TestCall::TestCondition).value == GlobalValue);
    CHECK(exec.log.Find("BT", TestCall::EnterState).value == StateDefault);

    allowed = true;
    REQUIRE(ChangeGlobals(exec, run, ChangedValue));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(exec.log.Find("C", TestCall::TestCondition, 1).value == ChangedValue);
    CHECK(exec.log.Find("AT", TestCall::EnterState).value == ChangedValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 활성인 상태를 다시 고른다. 유지되면(Default 규칙) 활성 자리를 갱신한다. 새로 만들면(ForceChanged,
// 완료된 상태) 새 자리가 새 값을 받고, 나가는 쪽(task·상태 변화 condition)은 옛 값을 본다(SRD58).
TEST(StateTreeParameters_StateReselect) {
    enum class Case : uint8 {
        Sustained,
        ForceChanged,
        Completed
    };

    for (const Case item : {Case::Sustained, Case::ForceChanged, Case::Completed}) {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const Guid globals = AddGlobals(exec, GlobalValue);
        const ObjectHandle root = exec.Root("Root");
        const Guid parameters = AddParameters(exec, root, StateDefault);
        const ObjectHandle task = exec.Task(root, "T");
        const ObjectHandle condition = exec.EnterCondition(root, "C", true);
        REQUIRE(globals != Guid{} && parameters != Guid{});
        REQUIRE(!task.IsNull() && !condition.IsNull());
        exec.Get<ProbeCondition>(condition)->stateChangeEvents = true;
        const bool completed = item == Case::Completed;
        const ObjectHandle transition =
            exec.Goto(root, completed ? Trigger::OnStateSucceeded : Trigger::OnTick, root);
        REQUIRE(!transition.IsNull());
        if (item == Case::ForceChanged) {
            exec.Get<StateTreeTransition>(transition)->reactivateTargetState = Rules::ForceChanged;
        }

        if (completed) {
            exec.Get<ProbeTask>(task)->tickResult = Status::Succeeded;
        }

        REQUIRE(FeedParameters(exec, globals, parameters));
        REQUIRE(FeedNode(exec, parameters, IdOf<ProbeTask>(exec, task)));
        REQUIRE(FeedNode(exec, parameters, IdOf<ProbeCondition>(exec, condition)));
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(exec.log.Find("T", TestCall::EnterState).value == GlobalValue);
        REQUIRE(ChangeGlobals(exec, run, ChangedValue));
        exec.log.Clear();
        REQUIRE(run.context.Tick(0.1f) == Status::Running);

        // tick은 아직 옛 매개변수를 읽는다(매개변수는 고를 때만 새로 복사된다).
        CHECK(exec.log.Find("T", TestCall::Tick).value == GlobalValue + 1);
        CHECK(exec.log.Find("C", TestCall::TestCondition).value == ChangedValue);
        const int32 leaving = item == Case::Sustained ? ChangedValue : GlobalValue;
        const StateTreeStateChangeType change = item == Case::Sustained
                                                    ? StateTreeStateChangeType::Sustained
                                                    : StateTreeStateChangeType::Changed;
        CHECK(exec.log.Find("T", TestCall::ExitState).changeType == change);
        CHECK(exec.log.Find("T", TestCall::ExitState).value == leaving);
        CHECK(exec.log.Find("C", TestCall::ExitState).value == leaving);
        CHECK(exec.log.Find("T", TestCall::EnterState).value == ChangedValue);
        CHECK(exec.log.Find("C", TestCall::EnterState).value == ChangedValue);
        CHECK(ActiveValue(run, "Root") == ChangedValue);
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 조상 task가 소스인데 같은 전환에서 함께 들어가 아직 없으면 그 복사만 빠지고 기본값으로 들어간다.
// 조상이 활성이 된 뒤 다시 고르면 그 값을 받는다.
TEST(StateTreeParameters_StateAncestorTaskSource) {
    constexpr int32 AncestorValue = 40;
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle child = exec.Child(root, "A");
    const ObjectHandle rootTask = exec.Task(root, "RT");
    const ObjectHandle childTask = exec.Task(child, "AT");
    const Guid parameters = AddParameters(exec, child, StateDefault);
    const ObjectHandle condition = exec.EnterCondition(child, "C", true);
    const ObjectHandle again = exec.Goto(child, Trigger::OnTick, child);
    REQUIRE(!rootTask.IsNull() && parameters != Guid{});
    REQUIRE(!condition.IsNull() && !again.IsNull());
    exec.Get<ProbeTask>(rootTask)->instance.value = AncestorValue;
    exec.Get<StateTreeTransition>(again)->reactivateTargetState = Rules::ForceChanged;
    REQUIRE(Link(exec, IdOf<ProbeTask>(exec, rootTask), ProbeField(exec, "value"), parameters,
                 BagValue()));
    REQUIRE(FeedNode(exec, parameters, IdOf<ProbeCondition>(exec, condition)));
    REQUIRE(FeedNode(exec, parameters, IdOf<ProbeTask>(exec, childTask)));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecRun run(templ, exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(exec.log.Find("C", TestCall::TestCondition).value == StateDefault);
    CHECK(exec.log.Find("AT", TestCall::EnterState).value == StateDefault);
    CHECK(logs.Count(LogLevel::Warning, ForcedFalseTemplate) == 0);

    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(exec.log.Find("C", TestCall::TestCondition, 1).value == AncestorValue + 1);
    CHECK(exec.log.Find("AT", TestCall::EnterState, 1).value == AncestorValue + 1);
    CHECK(run.context.Stop() == Status::Stopped);
}

// Tick 복사 마커: 켜면 task보다 먼저 다시 복사하고 끄면 그대로다. 그 상태에 tick할 task가 없어도
// 복사한다.
TEST(StateTreeParameters_StateTickCopy) {
    for (const bool copyOnTick : {true, false}) {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const Guid globals = AddGlobals(exec, GlobalValue);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle child = exec.Child(root, "A");
        const Guid rootParameters = AddParameters(exec, root, StateDefault);
        const Guid childParameters = AddParameters(exec, child, StateDefault);
        const ObjectHandle task = exec.Task(child, "AT");
        REQUIRE(globals != Guid{} && rootParameters != Guid{} && childParameters != Guid{});
        REQUIRE(!task.IsNull());
        exec.Get<StateTreeState>(root)->copyParameterBindingsOnTick = copyOnTick;
        exec.Get<StateTreeState>(child)->copyParameterBindingsOnTick = copyOnTick;
        // 전역 → Root(task 없음) → A → AT 사슬이 같은 Tick에 이어진다.
        REQUIRE(FeedParameters(exec, globals, rootParameters));
        REQUIRE(FeedParameters(exec, rootParameters, childParameters));
        REQUIRE(FeedNode(exec, childParameters, IdOf<ProbeTask>(exec, task)));
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(exec.log.Find("AT", TestCall::EnterState).value == GlobalValue);
        REQUIRE(ChangeGlobals(exec, run, ChangedValue));
        REQUIRE(run.context.Tick(0.1f) == Status::Running);
        const int32 seen = copyOnTick ? ChangedValue : GlobalValue;
        CHECK(exec.log.Find("AT", TestCall::Tick).value == seen + 1);
        CHECK(ActiveValue(run, "Root") == seen);
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 앞 상태의 task 실패가 완료 판정에 들면 상태 반복이 끝나 뒤 상태는 복사하지 않는다. 판정에 들지
// 않는 실패면 반복이 이어져 복사한다.
TEST(StateTreeParameters_StateTickCopyAfterFailure) {
    for (const bool considered : {true, false}) {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const Guid globals = AddGlobals(exec, GlobalValue);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle child = exec.Child(root, "A");
        const Guid parameters = AddParameters(exec, child, StateDefault);
        const ObjectHandle failing = exec.Task(root, "RT");
        REQUIRE(globals != Guid{} && parameters != Guid{});
        REQUIRE(!failing.IsNull() && !exec.Task(child, "AT").IsNull());
        exec.Get<ProbeTask>(failing)->tickResult = Status::Failed;
        exec.Get<ProbeTask>(failing)->consideredForCompletion = considered;
        exec.Get<StateTreeState>(child)->copyParameterBindingsOnTick = true;
        REQUIRE(FeedParameters(exec, globals, parameters));
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(ChangeGlobals(exec, run, ChangedValue));
        // 전환까지 가면 상태가 바뀌므로 task tick만 돌린다.
        static_cast<void>(run.context.TickUpdateTasks(0.1f));
        CHECK(exec.log.Count("RT", TestCall::Tick) == 1);
        CHECK(ActiveValue(run, "A") == (considered ? GlobalValue : ChangedValue));
        static_cast<void>(run.context.Stop());
    }
}

// TryFollowTransitions: 따라간 자식의 매개변수가 아직 들어가지 않은 follow 상태의 임시 자리를
// 읽는다.
TEST(StateTreeParameters_StateFollowChild) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const Guid globals = AddGlobals(exec, GlobalValue);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle follow = exec.Child(root, "F");
    const ObjectHandle child = exec.Child(follow, "C");
    const Guid followParameters = AddParameters(exec, follow, StateDefault);
    const Guid childParameters = AddParameters(exec, child, StateDefault);
    REQUIRE(globals != Guid{} && followParameters != Guid{} && childParameters != Guid{});
    exec.Get<StateTreeState>(follow)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!exec.Goto(follow, Trigger::OnTick, child).IsNull());
    REQUIRE(FeedParameters(exec, globals, followParameters));
    REQUIRE(FeedParameters(exec, followParameters, childParameters));
    REQUIRE(FeedNode(exec, followParameters, IdOf<ProbeTask>(exec, exec.Task(follow, "FT"))));
    REQUIRE(FeedNode(exec, childParameters, IdOf<ProbeTask>(exec, exec.Task(child, "CT"))));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.F.C"));
    CHECK(exec.log.Find("FT", TestCall::EnterState).value == GlobalValue);
    CHECK(exec.log.Find("CT", TestCall::EnterState).value == GlobalValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// TryFollowTransitions 사슬에서 같은 상태가 새 id로 다시 후보가 된다: P → G → X → P(새 id) → G(X가
// 사슬에 있어 막힘) → H. X의 enter condition이 전역을 바꾸므로 첫 P·G는 옛 값, 다시 고른 P·G·H는 새
// 값이어야 한다(앞 후보의 임시 자리를 상태로 찾으면 옛 값이 나온다).
TEST(StateTreeParameters_StateFollowNewId) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    PropertyBag changed;
    REQUIRE(MakeValueBag(exec, ChangedValue, changed));
    const Guid globals = AddGlobals(exec, GlobalValue);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle p = exec.Child(root, "P");
    const ObjectHandle g = exec.Child(p, "G");
    const ObjectHandle h = exec.Child(p, "H");
    const ObjectHandle x = exec.Child(root, "X");
    const Guid pParameters = AddParameters(exec, p, StateDefault);
    const Guid gParameters = AddParameters(exec, g, StateDefault);
    const Guid hParameters = AddParameters(exec, h, StateDefault);
    REQUIRE(globals != Guid{} && pParameters != Guid{});
    REQUIRE(gParameters != Guid{} && hParameters != Guid{});
    REQUIRE(FeedParameters(exec, globals, pParameters));
    REQUIRE(FeedParameters(exec, pParameters, gParameters));
    REQUIRE(FeedParameters(exec, pParameters, hParameters));
    exec.Get<StateTreeState>(g)->selectionBehavior = Behavior::TryFollowTransitions;
    exec.Get<StateTreeState>(x)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!exec.Goto(g, Trigger::OnTick, x).IsNull());
    REQUIRE(!exec.Goto(x, Trigger::OnTick, p).IsNull());
    const ObjectHandle gCondition = exec.EnterCondition(g, "GC", true);
    const ObjectHandle xCondition = exec.EnterCondition(x, "XC", true);
    REQUIRE(!gCondition.IsNull() && !xCondition.IsNull());
    exec.Get<ProbeCondition>(xCondition)->newGlobalParameters = &changed;
    REQUIRE(FeedNode(exec, gParameters, IdOf<ProbeCondition>(exec, gCondition)));
    REQUIRE(FeedNode(exec, pParameters, IdOf<ProbeTask>(exec, exec.Task(p, "PT"))));
    REQUIRE(FeedNode(exec, hParameters, IdOf<ProbeTask>(exec, exec.Task(h, "HT"))));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.P.H"));
    CHECK(exec.log.Count("XC", TestCall::TestCondition) == 1);
    REQUIRE(exec.log.Count("GC", TestCall::TestCondition) == 2);
    CHECK(exec.log.Find("GC", TestCall::TestCondition).value == GlobalValue);
    CHECK(exec.log.Find("GC", TestCall::TestCondition, 1).value == ChangedValue);
    CHECK(exec.log.Find("PT", TestCall::EnterState).value == ChangedValue);
    CHECK(exec.log.Find("HT", TestCall::EnterState).value == ChangedValue);
    CHECK(ActiveValue(run, "P") == ChangedValue && ActiveValue(run, "H") == ChangedValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 유지되는 상태를 다시 고르다 실패하면 활성 상태는 그대로지만 활성 자리에 복사한 값은 남는다(UE와
// 같다 — 8.6절 3).
TEST(StateTreeParameters_StateFailedReselect) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const Guid globals = AddGlobals(exec, GlobalValue);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle child = exec.Child(root, "A");
    const Guid parameters = AddParameters(exec, root, StateDefault);
    const ObjectHandle condition = exec.EnterCondition(root, "C", true);
    REQUIRE(globals != Guid{} && parameters != Guid{} && !condition.IsNull());
    REQUIRE(!exec.Task(child, "AT").IsNull());
    REQUIRE(!exec.Goto(child, Trigger::OnTick, root).IsNull());
    bool allowed = true;
    exec.Get<ProbeCondition>(condition)->resultSource = &allowed;
    REQUIRE(FeedParameters(exec, globals, parameters));
    REQUIRE(FeedNode(exec, parameters, IdOf<ProbeCondition>(exec, condition)));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(ActiveValue(run, "Root") == GlobalValue);
    allowed = false;
    REQUIRE(ChangeGlobals(exec, run, ChangedValue));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(exec.log.Find("C", TestCall::TestCondition, 1).value == ChangedValue);
    CHECK(exec.log.Count("AT", TestCall::ExitState) == 0);
    CHECK(ActiveValue(run, "Root") == ChangedValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

} // namespace state_tree_parameters_state_tests_file

} // namespace rocks::test
