#include "StateTreeDebugTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

// 노드의 실행 사건 시험이다(Docs/Design/StateTree 14.2·14.4절, SR8a): 전역 노드, condition의 결과와
// 상태 변화 콜백, utility 점수, event, 부른 에셋, 나란히 도는 tree, 주인 검사.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_debug_node_events_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using namespace state_tree_debug_test;
using Mode = StateTreeConditionEvaluationMode;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* OwnerError =
    "State Tree ({Asset}) is updated for a different owner than it was started for";
constexpr int32 SentValue = 7;

// 정한 주인을 대신하는 객체 접근이다.
class OwnedAccess final : public StateTreeObjectAccess {
public:
    OwnedAccess(ObjectRegistry& registry, const ObjectAccessContext& access,
                ObjectHandle owner) noexcept
        : StateTreeObjectAccess(registry, access), owner_(owner) {
    }

    ObjectHandle Owner() const noexcept override {
        return owner_;
    }

private:
    ObjectHandle owner_;
};

} // namespace

// 전역 노드의 시작·tick·멈춤이다. 시작 때는 evaluator만 tick한다.
TEST(StateTreeDebugEvents_Globals) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered && !exec.Root("Root").IsNull());
    REQUIRE(!exec.Evaluator("E").IsNull() && !exec.Task(ObjectHandle{}, "G").IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text(Kinds(Kind::Evaluator, Kind::Task));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(text.Takes("E.TreeStarted G.Entered E.Ticked"));
    CHECK(text.instances == 3);
    static_cast<void>(run.context.TickUpdateTasks(Step));
    CHECK(text.Takes("E.Ticked G.Ticked"));
    REQUIRE(run.context.Stop() == Status::Stopped);
    CHECK(text.Takes("G.Exited E.TreeStopped"));
}

// condition마다 결과를 낸다. 평가하지 않은 것은 instance가 없다.
TEST(StateTreeDebugEvents_Conditions) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(!exec.Task(a, "AT").IsNull() && !exec.Task(b, "BT").IsNull());
    const ObjectHandle go = exec.Goto(a, Trigger::OnTick, b);
    const ObjectHandle on = exec.TransitionCondition(go, "On", false);
    const ObjectHandle off = exec.TransitionCondition(go, "Off", true);
    REQUIRE(!exec.TransitionCondition(go, "Yes", true).IsNull());
    REQUIRE(!exec.TransitionCondition(go, "No", false).IsNull());
    REQUIRE(!on.IsNull() && !off.IsNull());
    exec.Get<ProbeCondition>(on)->evaluationMode = Mode::ForcedTrue;
    exec.Get<ProbeCondition>(off)->evaluationMode = Mode::ForcedFalse;
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    DebugText text(Kinds(Kind::Condition, Kind::Phase, Kind::Transition));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.context.TickTriggerTransitions() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(text.Takes(">Tick >TickTransitions >Trigger >Trigger(A) A>B.Evaluating "
                     ">TransitionConditions(A) On.ForcedSuccess Off.ForcedFailure Yes.Passed "
                     "No.Failed <TransitionConditions <Trigger <Trigger <TickTransitions <Tick"));
    CHECK(text.instances == 2);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 소스를 읽지 못한 condition은 따로 가리고 뒤 condition은 나오지 않는다. 상태 변화 콜백도 낸다.
TEST(StateTreeDebugEvents_ConditionSources) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle rt = exec.Task(root, "RT");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(!rt.IsNull() && !exec.Task(a, "AT").IsNull() && !exec.Task(b, "BT").IsNull());
    const ObjectHandle bound = exec.EnterCondition(a, "Bound", true);
    REQUIRE(!bound.IsNull() && !exec.EnterCondition(a, "After", true).IsNull());
    exec.Get<ProbeCondition>(bound)->stateChangeEvents = true;
    REQUIRE(state_tree_parameter_test::Link(
        exec, IdOf<ProbeTask>(exec, rt), ProbeField(exec, "value"),
        IdOf<ProbeCondition>(exec, bound), ProbeField(exec, "value")));
    REQUIRE(!exec.Goto(b, Trigger::OnTick, a).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text(Kinds(Kind::Condition, Kind::ConditionChange));
    run.data.SetDebugObserver(&text);

    // Root의 task가 아직 활성이 아니다.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(text.Takes("Bound.InternalForcedFailure"));
    CHECK(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.A"));
    CHECK(text.Takes("Bound.Passed After.Passed Bound:Entered"));
    CHECK(run.context.Stop() == Status::Stopped);
    CHECK(text.Takes("Bound:Exited"));
}

TEST(StateTreeDebugEvents_Utility) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    exec.Get<StateTreeState>(root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    REQUIRE(!exec.Consideration(exec.Child(root, "Low"), "L", 0.25f).IsNull());
    REQUIRE(!exec.Consideration(exec.Child(root, "High"), "H", 0.75f).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text(Kinds(Kind::Utility, Kind::State));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(text.Takes("Low=25 High=75 High.Selected Root.Entering Root.Entered High.Entering "
                     "High.Entered"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 보낸 event와 소비한 event다. 갱신 밖에서 보내도 낸다. 쓰지 않아 비워진 것은 소비가 아니다.
TEST(StateTreeDebugEvents_Events) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(!exec.Task(a, "AT").IsNull() && !exec.Task(b, "BT").IsNull());
    REQUIRE(!OnEvent(exec, a, b, EventDesc(exec.mode)).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    DebugText text(Kinds(Kind::EventSent, Kind::EventConsumed, Kind::Transition));
    run.data.SetDebugObserver(&text);
    REQUIRE(Send(exec, run.context, exec.other, SentValue + 1));
    REQUIRE(Send(exec, run.context, exec.mode, SentValue));
    CHECK(text.Takes("sent(8) sent(7)"));
    REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
    CHECK(text.Takes("A>B.Evaluating A>B.Requesting consumed(7) A>B.Applying"));

    // 문맥으로 바로 소비해도 낸다. 이미 없는 것은 내지 않는다.
    REQUIRE(Send(exec, run.context, exec.other, SentValue));
    StateTreeSharedEvent kept;
    run.context.ForEachEvent([&](const StateTreeSharedEvent& event) noexcept {
        kept = event;
        return StateTreeLoopEvents::Next;
    });
    REQUIRE(kept.Get() != nullptr);
    CHECK(run.context.ConsumeEvent(kept) && !run.context.ConsumeEvent(kept));
    CHECK(text.Takes("sent(7) consumed(7)"));

    // 대기열의 자리를 그대로 넘겨도 된다.
    REQUIRE(Send(exec, run.context, exec.other, SentValue));
    const StateTreeEventQueue& queue = run.data.Events();
    uint64 sequence = queue.LastSequence() - 1;
    const StateTreeSharedEvent* const slot = queue.Next(sequence, queue.LastSequence());
    REQUIRE(slot != nullptr);
    kept = {};
    CHECK(run.context.ConsumeEvent(*slot));
    CHECK(text.Takes("sent(7) consumed(7)"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 부른 에셋 안의 사건은 그 에셋의 template과 번호로 나온다.
TEST(StateTreeDebugEvents_LinkedAsset) {
    AssetTree tree;
    REQUIRE(tree.ready);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text(Kinds(Kind::State, Kind::Task, Kind::ActiveStates));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.Starts());
    CHECK(
        text.Takes("GT.Entered AG.Entered X.Selected Root.Entering RT.Entered Root.Entered "
                   "Call.Entering CT.Entered Call.Entered Fight.Entering FT.Entered Fight.Entered "
                   "X.Entering XT.Entered X.Entered [Root.Call.Fight.X]"));
    REQUIRE(run.Stops());
    CHECK(text.Takes("X.Exiting XT.Exited X.Exited Fight.Exiting FT.Exited Fight.Exited AG.Exited "
                     "Call.Exiting CT.Exited Call.Exited Root.Exiting RT.Exited Root.Exited "
                     "GT.Exited []"));
}

// 나란히 도는 tree의 사건도 맨 위 실행의 관찰자가 받는다. 번호는 자기 것이고 host를 싣는다.
TEST(StateTreeDebugEvents_Parallel) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text(Kinds(Kind::Instance, Kind::ActiveStates));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.Starts());
    CHECK(text.Takes("+Run +Run [Fight.X] [Root.A]"));
    const uint64 host = run.data.DebugId();
    CHECK(text.last == host && text.lastHost == 0);

    class LastHost final : public StateTreeDebugObserver {
    public:
        void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override {
            if (event.host != 0) {
                host = event.host;
                child = event.instance;
                childData = event.data;
            }
        }

        uint64 host = 0;
        uint64 child = 0;
        const StateTreeInstanceData* childData = nullptr;
    };

    LastHost nested;
    run.data.SetDebugObserver(&nested);
    CHECK(run.Ticks("Root.A"));
    CHECK(nested.host == host && nested.child != 0 && nested.child != host);

    // 뒤에 건 관찰자는 두 실행을 모두 처음부터 받는다.
    run.data.SetDebugObserver(&text);
    CHECK(run.Ticks("Root.A"));
    CHECK(text.Takes("+Run [Root.A] +Run [Fight.X]"));

    // 갱신 밖에서 안쪽 실행이 먼저 사건을 내도 host가 앞이다.
    run.data.SetDebugObserver(nullptr);
    run.data.SetDebugObserver(&text);
    {
        StateTreeExecutionContext inner(const_cast<StateTreeInstanceData&>(*nested.childData));
        InstancedStruct<> payload;
        REQUIRE(payload.Emplace<Vec3d>(tree.scene.registry.Types(), tree.scene.env.allocator));
        CHECK(inner.SendEvent({}, Move(payload)));
    }

    CHECK(text.Takes("+Run [Root.A] +Run [Fight.X]"));
    CHECK(run.Stops());
    CHECK(text.Takes("[] -Run(Stopped) [] -Run(Stopped)"));
}

// 다른 주인의 접근으로 갱신하면 실행마다 Error를 한 번 남긴다.
TEST(StateTreeDebugValidation_Owner) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(!exec.Task(root, "RT").IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text(Kinds());
    run.data.SetDebugObserver(&text);

    // 주인으로는 아무 객체나 쓴다.
    const OwnedAccess first(exec.scene.registry, exec.scene.access, exec.tree);
    const OwnedAccess second(exec.scene.registry, exec.scene.access, root);
    for (uint32 round = 1; round <= 2; ++round) {
        run.context.SetObjectAccess(&first);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(text.lastOwner == exec.tree);
        CHECK(logs.Count(LogLevel::Error, OwnerError) == round - 1);
        run.context.SetObjectAccess(&second);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.context.Stop() == Status::Stopped);
        CHECK(text.lastOwner == exec.tree);
        CHECK(logs.Count(LogLevel::Error, OwnerError) == round);
    }
}

} // namespace state_tree_debug_node_events_tests_file

} // namespace rocks::test
#endif
