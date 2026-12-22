#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>

// 스키마가 정하는 상태 선택 규칙의 시험이다(Docs/Design/StateTree 10.12절, SR4e): 완료된 소스와
// 대상, 소스 위의 완료, 다시 고른 대상, 전환의 변화 규칙, 에셋마다 다른 규칙. 전역이 끝난 에셋을
// 다시 여는 시험은 StateTreeReopenedAssetTests.cpp다.
namespace rocks::test {

namespace state_tree_selection_rules_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using Rules = StateTreeStateSelectionRules;
using Change = StateTreeTransitionChangeTypeRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr Rules CreatesNew = Rules::CompletedTransitionStatesCreateNewStates;
constexpr Rules FailsTransition = Rules::CompletedStateBeforeTransitionSourceFailsTransition;
constexpr Rules Reselected = Rules::ReselectedStateCreatesNewStates;

// Root[RT]{A[AT]{A1[A1T], A2[A2T]}}다. 시작하면 Root.A.A1이다.
struct RulesTree : AssetScene {
    explicit RulesTree(Rules rules) noexcept {
        scene.Schema(host)->selectionRules = rules;
        root = Root("Root");
        a = Child(root, "A");
        a1 = Child(a, "A1");
        a2 = Child(a, "A2");
        const ObjectHandle rt = Task(root, "RT");
        at = Task(a, "AT");
        const ObjectHandle a1t = Task(a1, "A1T");
        const ObjectHandle a2t = Task(a2, "A2T");
        ready = Ready() && !rt.IsNull() && !at.IsNull() && !a1t.IsNull() && !a2t.IsNull();
    }

    // 시작해 한 번 Tick한 드나들기와 활성 경로다.
    bool Gives(StringView path, StringView calls) noexcept {
        const SharedPtr<const StateTreeTemplate> templ = BuildOf(host);
        if (templ.Get() == nullptr) {
            return false;
        }

        ExecRun run(templ, scene.env.allocator, &names.dictionary);
        if (!run.ready || run.context.Start() != Status::Running) {
            return false;
        }

        // 시작하며 들어간 상태도 멈출 때까지 모두 나가야 한다.
        const uint32 entered = log.CountCalls(TestCall::EnterState);
        log.Clear();
        const bool reached = run.context.Tick(Step) == Status::Running && run.ActiveIs(path);
        const bool called = CallsAre(log, calls, EnterExit);
        return reached && called && run.context.Stop() == Status::Stopped && !log.Overflowed() &&
               log.CountCalls(TestCall::ExitState) ==
                   log.CountCalls(TestCall::EnterState) + entered;
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle a1;
    ObjectHandle a2;
    ObjectHandle at;
    bool ready = false;
};

} // namespace

// 규칙 값의 셈이다. 전환의 변화 규칙은 재선택 규칙만 바꾼다.
TEST(StateTreeSelectionRules_Values) {
    static_assert(Rules::Default == (CreatesNew | FailsTransition));
    static_assert(StateTreeHasRule(Rules::Default, CreatesNew));
    static_assert(!StateTreeHasRule(CreatesNew, Rules::Default));
    static_assert(!StateTreeHasRule(Rules::Default, Reselected));
    static_assert(StateTreeRulesForTransition(Rules::Default, Change::ForceChanged) ==
                  (Rules::Default | Reselected));
    static_assert(StateTreeRulesForTransition(Rules::Default | Reselected,
                                              Change::ForceSustained) == Rules::Default);
    static_assert(StateTreeRulesForTransition(CreatesNew | Reselected, Change::Default) ==
                  (CreatesNew | Reselected));
    // 스키마의 값이 template에 온다.
    for (const Rules rules : {Rules::None, Rules::Default, Rules::Default | Reselected}) {
        RulesTree tree(rules);
        REQUIRE(tree.ready);
        const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
        REQUIRE(templ.Get() != nullptr);
        CHECK(templ->StateSelectionRules() == rules);
    }
}

// 완료된 전환 소스 A가 자식 A2로 간다. 규칙이 있으면 A도 새로 들어가고, 없으면 A는 건드리지
// 않는다.
TEST(StateTreeSelectionRules_CompletedSource) {
    for (const bool creates : {true, false}) {
        RulesTree tree(creates ? Rules::Default : Rules::None);
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(tree.at)->tickResult = Status::Succeeded;
        REQUIRE(!tree.Goto(tree.a, Trigger::OnStateSucceeded, tree.a2).IsNull());
        CHECK(tree.Gives("Root.A.A2", creates ? "A1T.Exit+ AT.Exit+ AT.Enter+ A2T.Enter+"
                                              : "A1T.Exit+ A2T.Enter+"));
    }
}

// 완료된 대상 A로 다시 간다. 규칙이 없으면 이어 쓰고(Sustained) 완료만 지운다.
TEST(StateTreeSelectionRules_CompletedTarget) {
    for (const bool creates : {true, false}) {
        RulesTree tree(creates ? Rules::Default : Rules::None);
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(tree.at)->tickResult = Status::Succeeded;
        REQUIRE(!tree.Goto(tree.a, Trigger::OnStateSucceeded, tree.a).IsNull());
        CHECK(tree.Gives("Root.A.A1", creates ? "A1T.Exit+ AT.Exit+ AT.Enter+ A1T.Enter+"
                                              : "A1T.Exit= AT.Exit= AT.Enter= A1T.Enter="));
    }
}

// 이어 쓰는 상태의 완료를 지우므로 그 뒤 Tick에 완료 전환이 다시 나지 않는다.
TEST(StateTreeSelectionRules_SustainedResets) {
    RulesTree tree(Rules::None);
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.at)->tickResult = Status::Succeeded;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnStateSucceeded, tree.a).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
    REQUIRE(templ.Get() != nullptr);
    ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(run.context.Tick(Step) == Status::Running);
    // 노드는 template의 것이라 실행 중에 바꿀 수 없다. 완료가 남았는지는 다시 도는 Tick 호출로
    // 본다: 완료된 task는 Tick하지 않는다.
    tree.log.Clear();
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(tree.log.Count("AT", TestCall::Tick) == 1);
    CHECK(run.ActiveIs("Root.A.A1"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 소스 A1 위의 A가 완료된 채 A1 → A2 전환이 난다. 실패 규칙은 완료된 것을 새로 만드는 규칙과 함께일
// 때만 막는다. 막히면 완료가 뿌리로 되돌려 A를 새로 고른다.
TEST(StateTreeSelectionRules_CompletedBeforeSource) {
    for (const Rules rules :
         {Rules::None, CreatesNew, FailsTransition, CreatesNew | FailsTransition}) {
        RulesTree tree(rules);
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(tree.at)->tickResult = Status::Succeeded;
        REQUIRE(!tree.Goto(tree.a1, Trigger::OnTick, tree.a2).IsNull());
        const bool fails = rules == Rules::Default;
        CHECK(tree.Gives(fails ? "Root.A.A1" : "Root.A.A2",
                         fails ? "A1T.Exit+ AT.Exit+ RT.Exit= RT.Enter= AT.Enter+ A1T.Enter+"
                               : "A1T.Exit+ A2T.Enter+"));
    }
}

// A1에서 활성인 A로 간다. 스키마의 재선택 규칙을 전환이 끄고 켠다.
TEST(StateTreeSelectionRules_Reselected) {
    struct Row {
        Rules rules;
        Change change;
        bool changed;
    };

    for (const Row row :
         {Row{Rules::Default, Change::Default, false},
          Row{Rules::Default | Reselected, Change::Default, true},
          Row{Rules::Default | Reselected, Change::ForceSustained, false},
          Row{Rules::Default | Reselected, Change::ForceChanged, true},
          Row{Reselected, Change::Default, true}, Row{Rules::None, Change::ForceChanged, true}}) {
        RulesTree tree(row.rules);
        REQUIRE(tree.ready);
        const ObjectHandle toA = tree.Goto(tree.a1, Trigger::OnTick, tree.a);
        REQUIRE(!toA.IsNull());
        tree.Get<StateTreeTransition>(toA)->reactivateTargetState = row.change;
        CHECK(tree.Gives("Root.A.A1", row.changed ? "A1T.Exit+ AT.Exit+ AT.Enter+ A1T.Enter+"
                                                  : "A1T.Exit= AT.Exit= AT.Enter= A1T.Enter="));
    }
}

// 따라가는 전환도 그 전환의 변화 규칙으로 고른다. 새 상태 Follow가 이미 고른 Root로 간다.
TEST(StateTreeSelectionRules_Follow) {
    struct Row {
        Rules rules;
        Change change;
        bool changed;
    };

    for (const Row row : {Row{Rules::Default, Change::Default, false},
                          Row{Rules::Default, Change::ForceChanged, true},
                          Row{Rules::Default | Reselected, Change::Default, true},
                          Row{Rules::Default | Reselected, Change::ForceSustained, false}}) {
        RulesTree tree(row.rules);
        REQUIRE(tree.ready);
        const ObjectHandle follow = tree.Child(tree.root, "Follow");
        REQUIRE(!follow.IsNull());
        tree.Get<StateTreeState>(follow)->selectionBehavior =
            StateTreeStateSelectionBehavior::TryFollowTransitions;
        const ObjectHandle toRoot = tree.Goto(follow, Trigger::OnTick, tree.root);
        REQUIRE(!toRoot.IsNull() && !tree.Goto(tree.a1, Trigger::OnTick, follow).IsNull());
        tree.Get<StateTreeTransition>(toRoot)->reactivateTargetState = row.change;
        CHECK(tree.Gives("Root.A.A1",
                         row.changed ? "A1T.Exit+ AT.Exit+ RT.Exit+ RT.Enter+ AT.Enter+ A1T.Enter+"
                                     : "A1T.Exit+ AT.Exit+ AT.Enter+ A1T.Enter+"));
    }
}

// 대상을 고르지 못해 대신 고른 다음 형제도 같은 규칙으로 본다. 이미 활성인 B다.
TEST(StateTreeSelectionRules_Fallback) {
    for (const bool reselects : {false, true}) {
        RulesTree tree(reselects ? Rules::Default | Reselected : Rules::Default);
        REQUIRE(tree.ready);
        const ObjectHandle b = tree.Child(tree.root, "B");
        REQUIRE(!b.IsNull() && !tree.Task(b, "BT").IsNull());
        REQUIRE(!tree.EnterCondition(tree.a, "AC", false).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
        REQUIRE(templ.Get() != nullptr);
        ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running && run.ActiveIs("Root.B"));
        tree.log.Clear();
        run.context.RequestTransition(state_tree_exec_test::StateNamed(*templ, "A"),
                                      StateTreeTransitionPriority::Normal,
                                      StateTreeSelectionFallback::NextSelectableSibling);
        CHECK(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
        CHECK(
            CallsAre(tree.log, reselects ? "BT.Exit+ BT.Enter+" : "BT.Exit= BT.Enter=", EnterExit));
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 뿌리를 새로 고르면 전역은 이어 쓴다. 완료된 것을 새로 만들지 않는 규칙이면 전역의 완료도 지워
// 끝난 전역 task가 다시 돈다.
TEST(StateTreeSelectionRules_SustainedGlobals) {
    for (const bool creates : {true, false}) {
        RulesTree tree(creates ? Rules::Default : Rules::None);
        REQUIRE(tree.ready);
        const ObjectHandle done = tree.Task(ObjectHandle{}, "Done");
        REQUIRE(!done.IsNull() && !tree.Task(ObjectHandle{}, "Rest").IsNull());
        tree.Get<ProbeTask>(done)->tickResult = Status::Succeeded;
        tree.Get<StateTree>(tree.host)->globalTasksCompletion = StateTreeTaskCompletionType::All;
        const ObjectHandle again = tree.Goto(tree.a1, Trigger::OnTick, tree.root);
        REQUIRE(!again.IsNull());
        tree.Get<StateTreeTransition>(again)->reactivateTargetState = Change::ForceChanged;
        const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
        REQUIRE(templ.Get() != nullptr);
        ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.A.A1"));
        CHECK(tree.log.Count("Done", TestCall::Tick) == (creates ? 1u : 2u));
        CHECK(tree.log.Count("Rest", TestCall::Tick) == 2);
        CHECK(run.context.Stop() == Status::Stopped && Balanced(tree.log));
    }
}

// 같은 에셋의 Subtree를 부르는 상태 아래는 그 전환의 변화 규칙으로 고른다(에셋이 같다).
TEST(StateTreeSelectionRules_LinkedSubtree) {
    for (const bool sustains : {false, true}) {
        state_tree_linked_test::LinkedTree tree;
        REQUIRE(tree.ready);
        tree.scene.Schema(tree.tree)->selectionRules = Rules::Default | Reselected;
        const ObjectHandle toCall = tree.Goto(tree.root, Trigger::OnTick, tree.call);
        REQUIRE(!toCall.IsNull());
        tree.Get<StateTreeTransition>(toCall)->reactivateTargetState =
            sustains ? Change::ForceSustained : Change::Default;
        state_tree_delegate_test::DelegateRun run(tree);
        REQUIRE(run.started);
        tree.log.Clear();
        CHECK(run.Ticks("Root.Call.Sub.X"));
        CHECK(CallsAre(tree.log,
                       sustains ? "XT.Exit= ST.Exit= CT.Exit= CT.Enter= ST.Enter= XT.Enter="
                                : "XT.Exit+ ST.Exit+ CT.Exit+ CT.Enter+ ST.Enter+ XT.Enter+",
                       EnterExit));
        CHECK(run.Stops());
    }
}

// 다른 에셋을 부르는 상태 아래 frame은 그 에셋의 규칙으로만 고른다. 전환이 ForceSustained여도 부른
// 에셋의 재선택 규칙은 남는다.
TEST(StateTreeSelectionRules_LinkedAsset) {
    for (const bool reselects : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.scene.Schema(tree.host)->selectionRules = Rules::Default | Reselected;
        tree.scene.Schema(tree.asset)->selectionRules =
            reselects ? Rules::Default | Reselected : Rules::Default;
        const ObjectHandle toCall = tree.Goto(tree.root, Trigger::OnTick, tree.call);
        REQUIRE(!toCall.IsNull());
        tree.Get<StateTreeTransition>(toCall)->reactivateTargetState = Change::ForceSustained;
        AssetRun run(tree);
        REQUIRE(run.started);
        tree.log.Clear();
        CHECK(run.Ticks("Root.Call.Fight.X"));
        CHECK(CallsAre(tree.log,
                       reselects ? "XT.Exit+ FT.Exit+ AG.Exit= AE.TreeStop CT.Exit= CT.Enter= "
                                   "AE.TreeStart AG.Enter= FT.Enter+ XT.Enter+"
                                 : "XT.Exit= FT.Exit= AG.Exit= AE.TreeStop CT.Exit= CT.Enter= "
                                   "AE.TreeStart AG.Enter= FT.Enter= XT.Enter=",
                       EnterExitGlobals));
        CHECK(run.Stops());
    }
}

// 부르는 쪽이 완료된 연결 상태를 이어 써도, 부른 에셋의 규칙이 완료된 것을 새로 만들면 그 에셋을
// 새로 연다. 그 규칙도 없으면 열린 것을 이어 쓴다.
TEST(StateTreeSelectionRules_CompletedLinkedAsset) {
    for (const bool reopens : {true, false}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.scene.Schema(tree.host)->selectionRules = Rules::None;
        tree.scene.Schema(tree.asset)->selectionRules = reopens ? Rules::Default : Rules::None;
        tree.Finish(tree.ag, Status::Succeeded);
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.call).IsNull());
        AssetRun run(tree);
        REQUIRE(run.started);
        const StateTreeActiveStates before = run.context.ActiveStates();
        tree.log.Clear();
        CHECK(run.Ticks("Root.Call.Fight.X"));
        const StateTreeActiveStates& after = run.context.ActiveStates();
        REQUIRE(before.Num() == 4 && after.Num() == 4);
        // 연결 상태는 같은 것이다.
        CHECK(after[1] == before[1]);
        CHECK((after.TreeOf(2) != before.TreeOf(2)) == reopens);
        CHECK((after[2] == before[2]) == !reopens);
        CHECK(tree.log.Count("CT", TestCall::EnterState) == 1);
        CHECK(tree.log.Count("AE", TestCall::TreeStart) == 1);
        CHECK((run.data.TemplateOf(before.TreeOf(2)) == nullptr) == reopens);
        CHECK(run.Stops());
    }
}

} // namespace state_tree_selection_rules_tests_file

} // namespace rocks::test
