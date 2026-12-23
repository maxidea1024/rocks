#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeExternalDataCollector.h>
#include <StateTree/StateTreeExternalDataDesc.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>

// 다른 에셋을 부르는 상태가 들어가는 도중·도는 도중에 실패하거나 멈출 때의 시험이다(Docs/Design/
// StateTree 10.10절, SR4d1b): 연 에셋의 정리와 짝, 미룬 전환 요청, 외부 data 상한.
namespace rocks::test {

namespace state_tree_linked_asset_failure_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using state_tree_fixture::ProbeStopPoint;
using Requirement = StateTreeExternalDataRequirement;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* TooMuchExternalData =
    "State Tree ({Tree}) can't collect external data: more than {Views} context and external data "
    "values or {Trees} trees would share one execution context";

// EnterState가 두 번째로 불릴 때 자기를 실패로 끝내고 pending을 내린다.
class SecondEnterFails final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call == TestCall::EnterState && ++entered == 2) {
            pending = false;
            context.FinishTask(static_cast<const StateTreeRuntimeTask&>(node),
                               StateTreeFinishTaskType::Failed);
        }
    }

    uint32 entered = 0;
    // 아직 실패하지 않았다.
    bool pending = true;
};

// 부를 때마다 같은 값을 준다. 처음 부를 때 문맥에 전환을 요청할 수 있다.
class SharedCollector final : public StateTreeExternalDataCollector {
public:
    explicit SharedCollector(state_tree_test::TreeScene& scene) noexcept
        : type_(scene.registry.Types().AcquireValueType(GeneratedType<TestContextValue>::Id(),
                                                        TypeKind::Struct)) {
    }

    bool CollectExternalData(const StateTreeExecutionContext&, const StateTreeTemplate&,
                             Span<const StateTreeDataDesc>,
                             Span<StateTreeDataView> out) noexcept override {
        if (requester != nullptr) {
            requester->RequestTransition(target);
        }

        for (StateTreeDataView& view : out) {
            view = StateTreeDataView::Struct(type_.Value(), &value);
        }

        return true;
    }

    TestContextValue value;
    StateTreeExecutionContext* requester = nullptr;
    StateTreeStateHandle target;

private:
    Result<TypeLease> type_;
};

// 외부 data 하나를 바라는 전역 task를 지금 에셋에 더한다.
bool NeedExternalData(AssetScene& tree) noexcept {
    const ObjectHandle node =
        tree.scene.Node<state_tree_fixture::TestExternalDataTask>(tree.tree, "XD");
    auto* const task = tree.Get<state_tree_fixture::TestExternalDataTask>(node);
    if (task == nullptr) {
        return false;
    }

    task->firstType = GeneratedType<TestContextValue>::Id();
    task->firstRequirement = Requirement::Required;
    return tree.scene.Add(tree.tree, &StateTree::globalTasks, node);
}

} // namespace

// 부르는 상태의 task가 들어가다 실패하면 골라 둔 에셋은 들어가지 않은 채 닫힌다.
TEST(StateTreeLinkedAsset_EnterCallerFails) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.ct)->enterResult = Status::Failed;
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.data.GlobalSlotCount() == 1);
    CHECK(CallsAre(tree.log,
                   "GT.Enter+ AE.TreeStart AG.Enter+ RT.Enter+ CT.Enter+ AG.Exit+ AE.TreeStop",
                   EnterExitGlobals));
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Stops() && Balanced(tree.log));
}

// 유지한 채 멈춘 전역을 다시 시작하다 실패하면 부른 상태가 실패로 끝난다.
TEST(StateTreeLinkedAsset_RestartGlobalsFails) {
    AssetTree tree;
    REQUIRE(tree.ready);
    SecondEnterFails callback;
    tree.Get<ProbeTask>(tree.ag)->callback = &callback;
    // 완료 전환은 OnTick 전환이 없을 때만 보므로 실패한 뒤에는 막는다.
    const ObjectHandle again = tree.Goto(tree.root, Trigger::OnTick, tree.call);
    const ObjectHandle condition = tree.TransitionCondition(again, "TC", true);
    REQUIRE(!condition.IsNull());
    tree.Get<ProbeCondition>(condition)->resultSource = &callback.pending;
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.C"));
    CHECK(callback.entered == 2);
    // 다시 시작하지 못했으므로 그 아래 상태는 들어가지 않는다.
    CHECK(tree.log.Count("FT", TestCall::EnterState) == 0);
    CHECK(run.data.GlobalSlotCount() == 1);
    CHECK(run.Stops());
}

// 두 겹을 연 뒤 가장 안쪽 뿌리를 고르지 못하면 안쪽부터 닫는다.
TEST(StateTreeLinkedAsset_NestedSelectFails) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    const ObjectHandle deep = tree.Root("Deep");
    REQUIRE(!tree.Task(ObjectHandle{}, "DG").IsNull());
    REQUIRE(!tree.EnterCondition(deep, "DC", false).IsNull());
    tree.Use(tree.asset);
    REQUIRE(!tree.CallAsset(tree.fightState, "Inner", tree.third).IsNull());
    for (const ObjectHandle state : {tree.x, tree.y}) {
        tree.Get<StateTreeState>(state)->enabled = false;
    }

    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(CallsAre(tree.log,
                   "GT.Enter+ AE.TreeStart AG.Enter+ DG.Enter+ DG.Exit+ AG.Exit+ AE.TreeStop "
                   "RT.Enter+ BT.Enter+",
                   EnterExitGlobals));
    CHECK(run.Stops());
}

// 부른 에셋의 노드가 Tick 안에서 멈추면 모든 에셋이 안쪽부터 끝난다.
TEST(StateTreeLinkedAsset_StopInside) {
    for (const bool global : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(global ? tree.ag : tree.xt)->stopIn = ProbeStopPoint::Tick;
        AssetRun run(tree);
        REQUIRE(run.started);
        tree.log.Clear();
        CHECK(run.context.Tick(Step) == Status::Stopped);
        CHECK(CallsAre(tree.log,
                       "XT.Exit+ FT.Exit+ AG.Exit+ AE.TreeStop CT.Exit+ RT.Exit+ GT.Exit+",
                       EnterExitGlobals));
        CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);
    }
}

// 고르는 동안 시작한 전역 task의 요청은 다음 판정이 그 에셋의 첫 상태에서 소비한다. 그 에셋에
// 들어가지 않았으면 버린다.
TEST(StateTreeLinkedAsset_RequestWhileOpening) {
    for (const bool enters : {true, false}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
        tree.Get<StateTreeState>(tree.root)->selectionBehavior =
            StateTreeStateSelectionBehavior::TryEnterState;
        REQUIRE(!tree.Goto(tree.root, Trigger::OnTick, enters ? tree.call : tree.b).IsNull());
        const SharedPtr<const StateTreeTemplate> asset = tree.BuildOf(tree.asset);
        REQUIRE(asset.Get() != nullptr);
        const StateTreeStateHandle target = state_tree_exec_test::StateNamed(*asset, "Y");
        ProbeTask* const task = tree.Get<ProbeTask>(tree.ag);
        task->requestIn = ProbeStopPoint::EnterState;
        task->requestTarget = &target;
        if (!enters) {
            tree.Use(tree.asset);
            REQUIRE(!tree.EnterCondition(tree.fightState, "FC", false).IsNull());
            tree.Use(tree.host);
        }

        AssetRun run(tree);
        REQUIRE(run.started && run.ActiveIs("Root"));
        if (enters) {
            CHECK(run.Ticks("Root.Call.Fight.X"));
            CHECK(run.Ticks("Root.Call.Fight.Y"));
        } else {
            // 한 번 열렸다 닫힌 뒤에도 요청이 host의 상태를 건드리지 않는다.
            CHECK(run.Ticks("Root.B"));
            CHECK(run.Ticks("Root.B"));
            CHECK(tree.log.Count("AG", TestCall::EnterState) != 0);
        }

        CHECK(run.Stops() && Balanced(tree.log));
    }
}

// 외부 data 수집기가 요청한 전환은 고르기가 끝난 뒤의 판정이 본다.
TEST(StateTreeLinkedAsset_RequestWhileCollecting) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Get<StateTreeState>(tree.root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryEnterState;
    REQUIRE(!tree.Goto(tree.root, Trigger::OnTick, tree.call).IsNull());
    tree.Use(tree.asset);
    REQUIRE(NeedExternalData(tree));
    tree.Use(tree.host);
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready);
    SharedCollector collector(tree.scene);
    AssetRun run(templates, tree, tree.scene.env.allocator);
    run.context.SetExternalDataCollector(&collector);
    collector.requester = &run.context;
    collector.target = state_tree_exec_test::StateNamed(*templates.host, "C");
    REQUIRE(run.Starts() && run.ActiveIs("Root"));
    CHECK(run.Ticks("Root.Call.Fight.X"));
    CHECK(run.Stops() && Balanced(tree.log));
}

// 한 문맥이 모을 수 있는 외부 data는 첫 에셋까지 열여섯 묶음이다(SRD88). 넘으면 그 에셋만 부르지
// 못한다. 새 문맥은 다시 센다.
TEST(StateTreeLinkedAsset_ExternalDataLimit) {
    constexpr uint32 Called = StateTreeMaxExternalDataSets;
    constexpr uint64 FirstAsset = 10;
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    AssetScene tree;
    REQUIRE(tree.Ready());
    const ObjectHandle root = tree.Root("Root");
    ObjectHandle assets[Called];
    ObjectHandle calls[Called];
    for (uint32 index = 0; index < Called; ++index) {
        assets[index] = tree.scene.Tree(FirstAsset + index);
        tree.Use(assets[index]);
        // task가 없는 상태는 바로 끝나 뿌리로 돌아가므로 하나 둔다.
        REQUIRE(!tree.Task(tree.Root("Fight"), "FT").IsNull() && NeedExternalData(tree));
        tree.Use(tree.host);
        calls[index] = tree.CallAsset(root, "Call", assets[index]);
        REQUIRE(!calls[index].IsNull());
        if (index != 0) {
            REQUIRE(!tree.Goto(calls[index - 1], Trigger::OnTick, calls[index]).IsNull());
        }
    }

    SharedCollector collector(tree.scene);
    ExecRun run(tree.BuildOf(tree.host), tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    for (const ObjectHandle asset : assets) {
        const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(asset);
        REQUIRE(templ.Get() != nullptr && run.data.AddLinkedTemplate(templ));
    }

    run.context.SetExternalDataCollector(&collector);
    REQUIRE(run.context.Start() == Status::Running);
    // 첫 에셋이 한 묶음을 쓰므로 열다섯까지 부른다.
    for (uint32 index = 1; index + 1 < Called; ++index) {
        REQUIRE(run.context.Tick(Step) == Status::Running);
    }

    CHECK(logs.Count(LogLevel::Error, TooMuchExternalData) == 0);
    const uint32 last = run.context.ActiveStates().Frames()[1].tree;
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(logs.Count(LogLevel::Error, TooMuchExternalData) == 1);
    CHECK(run.context.ActiveStates().Frames()[1].tree == last);

    StateTreeExecutionContext fresh(run.data, &tree.names.dictionary);
    fresh.SetExternalDataCollector(&collector);
    CHECK(fresh.Tick(Step) == Status::Running);
    CHECK(fresh.ActiveStates().Frames()[1].tree != last);
    CHECK(logs.Count(LogLevel::Error, TooMuchExternalData) == 1);
    CHECK(fresh.Stop() == Status::Stopped);
}

} // namespace state_tree_linked_asset_failure_tests_file

} // namespace rocks::test
