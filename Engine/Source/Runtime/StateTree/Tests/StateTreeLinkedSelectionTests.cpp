#include "StateTreeLinkedTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// 여러 frame에서 고르기 시험이다(Docs/Design/StateTree 10.9절, SR4c1): 새 frame의 utility 점수가
// 읽는 값, 가운데 frame으로 가는 전환, 들어갈 수 없는 Subtree, 실패와 다시 시작.
namespace rocks::test {

namespace state_tree_linked_selection_tests_file {

namespace {

using namespace state_tree_linked_test;
using state_tree_fixture::ProbeConsideration;
using Behavior = StateTreeStateSelectionBehavior;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

// X의 점수가 되는 값(백분율)과 Y의 고정 점수다. X의 값을 읽을 수 있으면 X가 이긴다.
constexpr int32 HighPercent = 90;
constexpr float FixedScore = 0.5f;

} // namespace

// 자식의 점수는 그 자식을 고르기 전에 매긴다. 새 frame이면 앞 frame의 같은 상태가 가진
// 매개변수·event를 읽지 않고, 유지되는 frame이면 활성 값을 읽는다.
TEST(StateTreeLinked_UtilityReadsNoOldFrame) {
    for (const bool event : {false, true}) {
        for (const bool crosses : {false, true}) {
            LinkedTree tree;
            REQUIRE(tree.ready);
            const ObjectHandle other = tree.Linked(tree.root, "Other", tree.sub);
            REQUIRE(!other.IsNull());
            tree.Get<StateTreeState>(tree.sub)->selectionBehavior =
                Behavior::TrySelectChildrenWithHighestUtility;
            const ObjectHandle score = tree.Consideration(tree.x, "XS", 1.0f);
            REQUIRE(!score.IsNull() && !tree.Consideration(tree.y, "YS", FixedScore).IsNull());
            tree.Get<ProbeConsideration>(score)->scoreFromValue = true;
            if (event) {
                REQUIRE(RequireEvent(tree, tree.x,
                                     EventDesc(tree.mode, GeneratedType<TestContextValue>::Id())));
                REQUIRE(FeedProbe<ProbeConsideration>(tree, StateId(tree, tree.x), score));
            } else {
                const Guid parameters = AddParameters(tree, tree.x, HighPercent);
                REQUIRE(parameters != Guid{});
                REQUIRE(FeedNode(tree, parameters, IdOf<ProbeConsideration>(tree, score)));
            }

            REQUIRE(!tree.Goto(tree.y, Trigger::OnTick, tree.x).IsNull());
            REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, crosses ? other : tree.call).IsNull());
            DelegateRun run(tree);
            REQUIRE(run.started);
            CHECK(run.ActiveIs("Root.Call.Sub.Y"));
            REQUIRE(!event || Send(tree, run.context, tree.mode, HighPercent));
            CHECK(run.Ticks("Root.Call.Sub.X"));
            REQUIRE(!event || Send(tree, run.context, tree.mode, HighPercent));
            CHECK(run.Ticks(crosses ? "Root.Other.Sub.Y" : "Root.Call.Sub.X"));
            CHECK(run.Stops());
        }
    }
}

// 가장 깊은 frame에서 가운데 frame의 상태로 간다. 첫 frame은 그대로고, 막힌 대상 대신 다음 형제를
// 고르는 것도 그 frame 안이다.
TEST(StateTreeLinked_TransitionToMiddleFrame) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle deep = tree.Subtree(ObjectHandle{}, "Deep");
    const ObjectHandle middle = tree.Subtree(tree.sub, "Middle");
    const ObjectHandle refused = tree.Child(tree.sub, "P");
    const ObjectHandle chosen = tree.Child(tree.sub, "Q");
    const ObjectHandle toDeep = tree.Linked(tree.sub, "ToDeep", deep);
    const ObjectHandle toMiddle = tree.Linked(tree.sub, "ToMiddle", middle);
    REQUIRE(!tree.Task(deep, "DT").IsNull() && !tree.Task(middle, "MT").IsNull());
    REQUIRE(!tree.Task(chosen, "QT").IsNull());
    REQUIRE(!tree.EnterCondition(refused, "Refuse", false).IsNull());
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, toDeep).IsNull());
    REQUIRE(!tree.Goto(deep, Trigger::OnTick, tree.y).IsNull());
    REQUIRE(!tree.Goto(tree.y, Trigger::OnTick, toMiddle).IsNull());
    REQUIRE(!tree.Link(middle, Trigger::OnTick, Type::NextSelectableState).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.Call.Sub.ToDeep.Deep"));
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Sub.Y"));
    CHECK(CallsAre(tree.log, "DT.Exit+ YT.Enter+", EnterExit));
    CHECK(run.Ticks("Root.Call.Sub.ToMiddle.Middle"));
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Sub.Q"));
    CHECK(CallsAre(tree.log, "MT.Exit+ QT.Enter+", EnterExit));
    CHECK(run.Stops());
}

// 꺼졌거나 enter condition이 막는 Subtree를 부르는 상태는 고르지 못한다.
TEST(StateTreeLinked_SubtreeCantBeEntered) {
    for (const bool disabled : {false, true}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        if (disabled) {
            tree.Get<StateTreeState>(tree.sub)->enabled = false;
        } else {
            REQUIRE(!tree.EnterCondition(tree.sub, "Refuse", false).IsNull());
        }

        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.ActiveIs("Root.B") && FrameCount(run) == 1);
        CHECK(run.Stops());
    }
}

// 둘째 frame의 상태 매개변수는 그 frame의 자리에서 센다.
TEST(StateTreeLinked_ParametersInLaterFrame) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    const Guid outer = AddParameters(tree, tree.root, 3);
    const Guid inner = AddParameters(tree, tree.x, 7);
    REQUIRE(outer != Guid{} && inner != Guid{});
    REQUIRE(FeedNode(tree, outer, IdOf<ProbeTask>(tree, tree.rt)));
    REQUIRE(FeedNode(tree, inner, IdOf<ProbeTask>(tree, tree.xt)));
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    CHECK(ActiveValue(run, "Root") == 3 && ActiveValue(run, "X") == 7);
    CHECK(tree.log.Find("RT", TestCall::EnterState).value == 3);
    CHECK(tree.log.Find("XT", TestCall::EnterState).value == 7);
    CHECK(run.Stops());
}

// Subtree 안에서 들어가기가 실패해도 부른 상태의 완료 전환이 돈다. 여러 frame에서 멈춘 뒤 다시
// 시작할 수 있다.
TEST(StateTreeLinked_EnterFailsAndRestart) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.xt)->enterResult = Status::Failed;
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Stops());
    CHECK(run.data.ActiveSlotCount() == 0);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Stops());
}

// 둘째 frame task의 약한 문맥으로 task를 끝내면 그 frame의 완료로 이어진다.
TEST(StateTreeLinked_WeakFinish) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    StateTreeWeakExecutionContext weak;
    CallbackOf capture([&weak](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                               TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        }
    });
    REQUIRE(tree.Add(tree.x, "Capture", &capture) != Guid{});
    REQUIRE(!tree.Link(tree.x, Trigger::OnStateSucceeded, Type::Succeeded).IsNull());
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
    weak = {};
}

} // namespace state_tree_linked_selection_tests_file

} // namespace rocks::test
