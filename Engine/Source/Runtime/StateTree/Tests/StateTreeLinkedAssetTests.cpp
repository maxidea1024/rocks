#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>

// 다른 에셋을 부르는 상태의 실행 시험이다(Docs/Design/StateTree 10.10절, SR4d1b): 콜백 순서, 유지와
// 새로 들어가기, 부른 에셋의 전역이 끝날 때, 세 겹, 부른 에셋 안의 Subtree와 뿌리 바꾸기.
namespace rocks::test {

namespace state_tree_linked_asset_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using Priority = StateTreeTransitionPriority;
using Rule = StateTreeTransitionChangeTypeRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

} // namespace

// 부른 에셋의 전역은 고르는 동안 시작하고, 상태 앞에서 돌고, 상태 뒤에 멈춘다.
TEST(StateTreeLinkedAsset_Order) {
    AssetTree tree;
    REQUIRE(tree.ready);
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.ActiveIs("Root.Call.Fight.X"));
    CHECK(CallsAre(tree.log,
                   "GT.Enter+ AE.TreeStart AG.Enter+ RT.Enter+ CT.Enter+ FT.Enter+ XT.Enter+",
                   EnterExitGlobals));
    const StateTreeActiveStates& active = run.context.ActiveStates();
    REQUIRE(active.Frames().Size() == 2);
    CHECK(active.Frames()[0].tree != active.Frames()[1].tree);
    CHECK(run.data.TemplateOf(active.Frames()[0].tree) == run.data.Template());
    CHECK(run.data.TemplateOf(active.Frames()[1].tree) == run.asset.Get());
    CHECK(run.data.TemplateOf(0) == nullptr);
    CHECK(run.data.GlobalSlotCount() == 3);

    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.X"));
    CHECK(CallsAre(tree.log, "GT.Tick RT.Tick CT.Tick AE.Tick AG.Tick FT.Tick XT.Tick"));

    tree.log.Clear();
    CHECK(run.Stops());
    CHECK(CallsAre(tree.log, "XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ RT.Exit+ GT.Exit+",
                   EnterExitGlobals));
}

// 부른 에셋 안의 전환은 그 에셋의 상태만 바꾼다. 두 에셋의 상태 번호가 겹쳐도 섞이지 않는다.
TEST(StateTreeLinkedAsset_TransitionInside) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    CHECK(TickGives(tree, "Root.Call.Fight.Y", "XT.Exit+ YT.Enter+"));
}

// 나가면 전역도 멈추고 자리를 없앤다. 다시 부르면 새 전역이다. 오래 되풀이해도 자리가 늘지 않는다.
TEST(StateTreeLinkedAsset_LeaveAndReturn) {
    constexpr uint32 Rounds = 20;
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    const usize slots = run.data.ActiveSlotCount();
    uint32 last = run.context.ActiveStates().Frames()[1].tree;
    for (uint32 round = 0; round < Rounds; ++round) {
        tree.log.Clear();
        REQUIRE(run.Ticks("Root.B"));
        CHECK(CallsAre(tree.log, "XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ BT.Enter+",
                       EnterExitGlobals));
        CHECK(run.data.GlobalSlotCount() == 1 && run.data.TemplateOf(last) == nullptr);
        tree.log.Clear();
        REQUIRE(run.Ticks("Root.Call.Fight.X"));
        CHECK(CallsAre(tree.log, "AE.TreeStart AG.Enter+ BT.Exit+ CT.Enter+ FT.Enter+ XT.Enter+",
                       EnterExitGlobals));
        CHECK(run.data.ActiveSlotCount() == slots && run.data.GlobalSlotCount() == 3);
        CHECK(run.context.ActiveStates().Frames()[1].tree != last);
        last = run.context.ActiveStates().Frames()[1].tree;
    }

    CHECK(run.Stops());
}

// 부르는 상태를 다시 고르면 활성인 에셋을 이어 쓰고, ForceChanged면 새 전역을 시작한 뒤 옛것을
// 멈춘다.
TEST(StateTreeLinkedAsset_Reselect) {
    for (const bool changed : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle again = tree.Goto(tree.root, Trigger::OnTick, tree.call);
        REQUIRE(!again.IsNull());
        if (changed) {
            tree.Get<StateTreeTransition>(again)->reactivateTargetState = Rule::ForceChanged;
        }

        CHECK(TickGives(tree, "Root.Call.Fight.X",
                        changed ? "AE.TreeStart AG.Enter+ XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop "
                                  "CT.Exit+ CT.Enter+ FT.Enter+ XT.Enter+"
                                : "XT.Exit= FT.Exit= AG.Exit= AE.TreeStop CT.Exit= CT.Enter= "
                                  "AE.TreeStart AG.Enter= FT.Enter= XT.Enter="));
    }
}

// 부른 에셋 안에서 다른 맨 위 상태로 가도 전역은 계속 돈다(SRD90).
TEST(StateTreeLinkedAsset_OtherRoot) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.otherState).IsNull());
    REQUIRE(!tree.Goto(tree.otherState, Trigger::OnTick, tree.fightState).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    const uint32 id = run.context.ActiveStates().Frames()[1].tree;
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Other"));
    CHECK(CallsAre(tree.log, "XT.Exit+ FT.Exit+ OT.Enter+", EnterExitGlobals));
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.X"));
    CHECK(CallsAre(tree.log, "OT.Exit+ FT.Enter+ XT.Enter+", EnterExitGlobals));
    CHECK(run.context.ActiveStates().Frames()[1].tree == id);
    CHECK(run.Stops());
}

// 부른 에셋의 뿌리를 새 상태로 다시 고르면 전역은 유지한 채 멈췄다 다시 시작한다.
TEST(StateTreeLinkedAsset_ReenterRoot) {
    AssetTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle again = tree.Goto(tree.x, Trigger::OnTick, tree.fightState);
    REQUIRE(!again.IsNull());
    tree.Get<StateTreeTransition>(again)->reactivateTargetState = Rule::ForceChanged;
    CHECK(TickGives(tree, "Root.Call.Fight.X",
                    "XT.Exit+ FT.Exit+ AG.Exit= AE.TreeStop AE.TreeStart AG.Enter= FT.Enter+ "
                    "XT.Enter+"));
}

// 부른 에셋의 전역 task가 끝나면 그 상태들은 돌지 않고, 부른 상태가 그 결과로 끝난다.
TEST(StateTreeLinkedAsset_GlobalsComplete) {
    for (const Status result : {Status::Succeeded, Status::Failed}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.Finish(tree.ag, result);
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
        AssetRun run(tree);
        REQUIRE(run.started);
        tree.log.Clear();
        CHECK(run.Ticks(result == Status::Succeeded ? "Root.B" : "Root.C"));
        CHECK(CallsAre(tree.log, "GT.Tick RT.Tick CT.Tick AE.Tick AG.Tick", Calls(TestCall::Tick)));
        // 부른 상태는 전환 판정에서 끝나므로 이 Tick의 완료 알림은 없다(UE와 같다).
        CHECK(tree.log.CountCalls(TestCall::StateCompleted) == 0);
        CHECK(run.Stops());
        CHECK(run.data.ExecutionState().treeRunStatus == Status::Unset);
    }
}

// 부른 상태의 task가 먼저 끝냈으면 그 결과를 둔다.
TEST(StateTreeLinkedAsset_CallerCompletesFirst) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Finish(tree.ct, Status::Failed);
    tree.Finish(tree.ag, Status::Succeeded);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Stops());
}

// 앞 상태가 실패해 그 frame이 멈춰도 부른 에셋의 전역은 돈다. 더 깊은 frame의 task는 돌지 않는다.
TEST(StateTreeLinkedAsset_FailureAboveTicksGlobals) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Finish(tree.rt, Status::Failed);
    REQUIRE(!tree.Goto(tree.root, Trigger::OnStateFailed, tree.b).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(tree.log.Count("AG", TestCall::Tick) == 1 && tree.log.Count("AE", TestCall::Tick) == 1);
    CHECK(tree.log.Count("CT", TestCall::Tick) == 0 && tree.log.Count("FT", TestCall::Tick) == 0);
    CHECK(run.Stops());
}

// 부른 에셋 안의 Succeeded 대상 전환은 부른 상태를 끝내고 전체는 계속 돈다.
TEST(StateTreeLinkedAsset_CompletionTarget) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
    REQUIRE(!tree.Link(tree.x, Trigger::OnTick, Type::Succeeded).IsNull());
    CHECK(TickGives(tree, "Root.B", "XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ BT.Enter+"));
}

// 부른 에셋의 전역 전환 task가 낸 요청은 그 에셋의 것이다: 상태면 그 에셋의 상태, 끝이면 부른
// 상태의 끝이다.
TEST(StateTreeLinkedAsset_GlobalRequest) {
    for (const bool completes : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
        const SharedPtr<const StateTreeTemplate> asset = tree.BuildOf(tree.asset);
        REQUIRE(asset.Get() != nullptr);
        const StateTreeStateHandle target = completes
                                                ? StateTreeCompletionHandle(Status::Succeeded)
                                                : state_tree_exec_test::StateNamed(*asset, "Y");
        ProbeTask* const task = tree.Get<ProbeTask>(tree.ag);
        task->shouldAffectTransitions = true;
        task->requestIn = state_tree_fixture::ProbeStopPoint::TriggerTransitions;
        task->requestTarget = &target;
        CHECK(TickGives(tree, completes ? "Root.B" : "Root.Call.Fight.Y",
                        completes ? "XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ BT.Enter+"
                                  : "XT.Exit+ YT.Enter+"));
    }
}

// 부른 에셋이 다시 다른 에셋을 부른다. 가운데 에셋의 전환은 그 아래만 닫는다. 끝난 결과는 한 겹씩
// 올라간다.
TEST(StateTreeLinkedAsset_ThreeAssets) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    const ObjectHandle deep = tree.Root("Deep");
    const ObjectHandle dt = tree.Task(deep, "DT");
    const ObjectHandle dg = tree.Task(ObjectHandle{}, "DG");
    REQUIRE(!dt.IsNull() && !dg.IsNull());
    tree.Finish(dg, Status::Succeeded);
    tree.Get<ProbeTask>(dg)->ticksBeforeResult = 1;
    tree.Use(tree.asset);
    const ObjectHandle inner = tree.CallAsset(tree.fightState, "Inner", tree.third);
    REQUIRE(!tree.Task(inner, "IT").IsNull());
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, inner).IsNull());
    REQUIRE(!tree.Goto(inner, Trigger::OnStateSucceeded, tree.y).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.Inner.Deep"));
    CHECK(CallsAre(tree.log, "DG.Enter+ XT.Exit+ IT.Enter+ DT.Enter+", EnterExitGlobals));
    CHECK(FrameCount(run) == 3);
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.Inner.Deep"));
    CHECK(CallsAre(tree.log,
                   "GT.Tick RT.Tick CT.Tick AE.Tick AG.Tick FT.Tick IT.Tick DG.Tick DT.Tick"));
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.Y"));
    CHECK(CallsAre(tree.log, "DT.Exit+ DG.Exit+ IT.Exit+ YT.Enter+", EnterExitGlobals));
    CHECK(FrameCount(run) == 2);
    CHECK(run.Stops());
}

// 부른 에셋 안의 Subtree frame은 같은 실행 tree다. 전역은 한 번만 돈다.
TEST(StateTreeLinkedAsset_SubtreeInside) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Use(tree.asset);
    const ObjectHandle sub = tree.Subtree(ObjectHandle{}, "Sub");
    REQUIRE(!tree.Task(sub, "ST").IsNull());
    const ObjectHandle inner = tree.Linked(tree.fightState, "Inner", sub);
    REQUIRE(!tree.Task(inner, "IT").IsNull());
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, inner).IsNull());
    REQUIRE(!tree.Goto(sub, Trigger::OnTick, tree.y).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.Inner.Sub"));
    CHECK(CallsAre(tree.log, "XT.Exit+ IT.Enter+ ST.Enter+", EnterExitGlobals));
    const Span<const StateTreeActiveFrame> frames = run.context.ActiveStates().Frames();
    REQUIRE(frames.Size() == 3);
    CHECK(frames[1].tree == frames[2].tree);
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Fight.Y"));
    CHECK(tree.log.Count("AG", TestCall::Tick) == 1);
    CHECK(CallsAre(tree.log, "ST.Exit+ IT.Exit+ YT.Enter+", EnterExitGlobals));
    CHECK(run.Stops());
}

// 두 상태가 같은 에셋을 번갈아 부른다. 고르는 동안 두 실행이 함께 있어도 섞이지 않는다.
TEST(StateTreeLinkedAsset_TwoCallers) {
    AssetTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle second = tree.CallAsset(tree.root, "Second", tree.asset);
    REQUIRE(!tree.Task(second, "S2").IsNull());
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, second).IsNull());
    CHECK(TickGives(tree, "Root.Second.Fight.X",
                    "AE.TreeStart AG.Enter+ XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ "
                    "S2.Enter+ FT.Enter+ XT.Enter+"));
}

// 부모의 더 높은 우선순위 전환이 부른 에셋을 통째로 내보낸다.
TEST(StateTreeLinkedAsset_TransitionFromParent) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    REQUIRE(!tree.Goto(tree.root, Trigger::OnTick, tree.b, Priority::High).IsNull());
    CHECK(TickGives(tree, "Root.B", "XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ BT.Enter+"));
}

// 어느 할당이 실패해도 들어간 task와 시작한 전역은 모두 끝나고 남는 자리와 블록이 없다.
TEST(StateTreeLinkedAsset_AllocationFailure) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready);
    TreeLiveAllocator allocator(tree.scene.env.allocator);
    const auto runAll = [&](uint64 failFrom, bool once) noexcept {
        tree.log.Clear();
        // 앞 시도의 실패 설정이 남아 있으면 실행 상태도 만들지 못해 아무것도 보지 않는다.
        allocator.FailFrom(0);
        AssetRun run(templates, tree, allocator);
        CHECK(run.ready);
        if (once) {
            allocator.FailOnce(failFrom);
        } else {
            allocator.FailFrom(failFrom);
        }

        static_cast<void>(run.context.Start());
        static_cast<void>(run.context.Tick(Step));
        static_cast<void>(run.context.Tick(Step));
        const bool reached = FrameCount(run) == 2;
        static_cast<void>(run.context.Stop());
        CHECK(run.data.ActiveSlotCount() == 0 && run.data.GlobalSlotCount() == 0);
        CHECK(Balanced(tree.log));
        return reached;
    };
    REQUIRE(runAll(0, false));
    const uint64 needed = allocator.attempts;
    REQUIRE(needed > 0 && allocator.live == 0);
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        CHECK(!runAll(attempt, false));
        CHECK(allocator.live == 0);
        static_cast<void>(runAll(attempt, true));
        CHECK(allocator.live == 0);
    }
}

} // namespace state_tree_linked_asset_tests_file

} // namespace rocks::test
