#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>

// 이어 쓰는 연결 상태가 전역이 끝난 에셋을 다시 여는 시험이다(Docs/Design/StateTree 10.12절, SR4e):
// 다시 열다 고르지 못함, 더 높은 전환에 밀림, 부른 상태의 실패, 옛 tree의 값을 읽지 않음.
namespace rocks::test {

namespace state_tree_reopened_asset_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using Rules = StateTreeStateSelectionRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// EnterState가 두 번째로 불릴 때 자기를 실패로 끝낸다.
class SecondEnterFails final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call == TestCall::EnterState && ++entered == 2) {
            context.FinishTask(static_cast<const StateTreeRuntimeTask&>(node),
                               StateTreeFinishTaskType::Failed);
        }
    }

    uint32 entered = 0;
};

// 첫 Tick에 AG가 끝나 Call이 자기로 다시 간다. host의 규칙은 Call을 이어 쓰고 asset의 규칙은
// 끝난 에셋을 새로 연다.
struct ReopenTree : AssetTree {
    ReopenTree() noexcept {
        scene.Schema(host)->selectionRules = Rules::None;
        scene.Schema(asset)->selectionRules = Rules::Default;
        Finish(ag, Status::Succeeded);
        ready = ready && !Goto(call, Trigger::OnStateSucceeded, call).IsNull();
    }

    // 시작해 한 번 Tick하면 calls를 거쳐 path에 이르고, 남는 tree가 없다.
    bool Gives(StringView path, StringView calls) noexcept {
        AssetRun run(*this);
        if (!run.started) {
            return false;
        }

        const uint32 entered = log.CountCalls(TestCall::EnterState);
        const uint32 begun = log.CountCalls(TestCall::TreeStart);
        log.Clear();
        const bool reached = run.Ticks(path) && run.data.GlobalSlotCount() == 1;
        const bool called = CallsAre(log, calls, EnterExitGlobals);
        return reached && called && run.Stops() && !log.Overflowed() &&
               log.CountCalls(TestCall::ExitState) ==
                   log.CountCalls(TestCall::EnterState) + entered &&
               log.CountCalls(TestCall::TreeStop) == log.CountCalls(TestCall::TreeStart) + begun;
    }
};

} // namespace

// 다시 연 에셋의 뿌리를 고르지 못하거나 전역이 바로 실패하면 새 tree만 닫고 전환이 실패한다. 다음
// 전환이 Call을 나가며 옛 tree를 닫는다.
TEST(StateTreeReopenedAsset_SelectFails) {
    for (const bool globals : {false, true}) {
        ReopenTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
        bool allowed = true;
        SecondEnterFails callback;
        if (globals) {
            tree.Get<ProbeTask>(tree.ag)->callback = &callback;
        } else {
            tree.Use(tree.asset);
            const ObjectHandle condition = tree.EnterCondition(tree.fightState, "FC", true);
            REQUIRE(!condition.IsNull());
            tree.Get<ProbeCondition>(condition)->resultSource = &allowed;
            tree.Use(tree.host);
        }

        AssetRun run(tree);
        REQUIRE(run.started);
        allowed = false;
        tree.log.Clear();
        CHECK(run.Ticks("Root.B"));
        CHECK(CallsAre(tree.log,
                       "AE.TreeStart AG.Enter+ AG.Exit+ AE.TreeStop XT.Exit+ FT.Exit+ AG.Exit+ "
                       "AE.TreeStop CT.Exit+ BT.Enter+",
                       EnterExitGlobals));
        CHECK(run.data.GlobalSlotCount() == 1);
        CHECK(run.Stops());
    }
}

// 더 높은 전환에 밀리면 다시 연 tree는 들어가지 않은 채 닫힌다.
TEST(StateTreeReopenedAsset_Displaced) {
    ReopenTree tree;
    REQUIRE(tree.ready);
    // 완료 전환은 다른 전환이 없을 때만 보므로 OnTick 전환으로 다시 연다.
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.call).IsNull());
    REQUIRE(
        !tree.Goto(tree.root, Trigger::OnTick, tree.c, StateTreeTransitionPriority::High).IsNull());
    CHECK(tree.Gives("Root.C", "AE.TreeStart AG.Enter+ AG.Exit+ AE.TreeStop XT.Exit+ FT.Exit+ "
                               "AG.Exit+ AE.TreeStop CT.Exit+ CCT.Enter+"));
}

// 이어 쓰는 Call의 task가 다시 들어가다 실패하면 다시 연 tree는 들어가지 않은 채 닫힌다.
TEST(StateTreeReopenedAsset_CallerFails) {
    ReopenTree tree;
    REQUIRE(tree.ready);
    SecondEnterFails callback;
    tree.Get<ProbeTask>(tree.ct)->callback = &callback;
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
    CHECK(tree.Gives("Root.C", "AE.TreeStart AG.Enter+ XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop "
                               "CT.Exit= CT.Enter= AG.Exit+ AE.TreeStop CT.Exit+ CCT.Enter+"));
}

// 다시 여는 동안 새 tree의 condition은 옛 tree의 같은 상태가 가진 값을 읽지 않는다.
TEST(StateTreeReopenedAsset_ReadsNoOldData) {
    ReopenTree tree;
    REQUIRE(tree.ready);
    tree.Use(tree.asset);
    // X는 FT의 값을 읽을 수 있을 때만 들어간다.
    const ObjectHandle condition = tree.EnterCondition(tree.x, "Reads", true);
    REQUIRE(!condition.IsNull());
    const StateTreeBindingSegment value[] = {ProbeField(tree, "value")};
    REQUIRE(BindPath(tree, IdOf<ProbeTask>(tree, tree.ft), Segments(value),
                     IdOf<ProbeCondition>(tree, condition), Segments(value)));
    tree.Use(tree.host);
    AssetRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Fight.Y"));
    const uint32 before = run.context.ActiveStates().TreeOf(2);
    CHECK(run.Ticks("Root.Call.Fight.Y"));
    CHECK(run.context.ActiveStates().TreeOf(2) != before);
    CHECK(run.Stops());
}

} // namespace state_tree_reopened_asset_tests_file

} // namespace rocks::test
