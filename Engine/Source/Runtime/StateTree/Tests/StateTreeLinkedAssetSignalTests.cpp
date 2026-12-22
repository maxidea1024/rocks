#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.generated.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.h>

// 다른 에셋을 부르는 상태의 실행 시험이다(Docs/Design/StateTree 10.10절, SR4d1b): delegate, 지연
// 전환, event, 약한 문맥, 일정 tick, 실행 runtime data, 전역 매개변수.
namespace rocks::test {

namespace state_tree_linked_asset_signal_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using state_tree_fixture::ProbeExecutionRuntimeData;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::AddParameters;
using state_tree_parameter_test::FeedNode;
using state_tree_parameter_test::FeedParameters;
using state_tree_parameter_test::MakeValueBag;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr float Delay = 0.5f;
constexpr int32 FirstCount = 100;
// 서로 달라야 어디서 온 값인지 가린다.
constexpr int32 HostValue = 5;
constexpr int32 AssetValue = 2;
constexpr int32 OwnValue = 10;
constexpr int32 ChangedValue = 8;
constexpr int32 WrittenValue = 42;

StateTreeStateHandle StateIn(const StateTreeTemplate& templ, StringView name) noexcept {
    return state_tree_exec_test::StateNamed(templ, name);
}

// Tick마다 자기 first를 알린다(speaks가 참일 때).
class Speaker final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call == TestCall::Tick && speaks) {
            context.BroadcastDelegate(DelegatesOf(context, node).first);
        }
    }

    bool speaks = false;
};

// EnterState마다 약한 문맥을 남긴다.
class Keeper final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
              TestCall call) noexcept override {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        }
    }

    StateTreeWeakExecutionContext weak;
};

} // namespace

// 두 에셋의 dispatcher 번호는 겹친다. 알림은 낸 에셋의 전환만 깨운다.
TEST(StateTreeLinkedAsset_Delegates) {
    for (const bool fromAsset : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        Speaker hostSpeaker;
        Speaker assetSpeaker;
        const Guid hostSource = tree.Add(tree.root, "HS", &hostSpeaker);
        REQUIRE(tree.Hear(tree.OnDelegate(tree.root, tree.b), hostSource, "first"));
        tree.Use(tree.asset);
        const Guid assetSource = tree.Add(tree.fightState, "AS", &assetSpeaker);
        REQUIRE(tree.Hear(tree.OnDelegate(tree.x, tree.y), assetSource, "first"));
        AssetRun run(tree);
        REQUIRE(run.started && run.Ticks("Root.Call.Fight.X"));
        (fromAsset ? assetSpeaker : hostSpeaker).speaks = true;
        CHECK(run.Ticks(fromAsset ? "Root.Call.Fight.Y" : "Root.B"));
        CHECK(run.Stops());
    }
}

// 부른 에셋의 전역 노드가 묶은 콜백은 그 에셋이 닫힐 때 사라진다. 남아 있으면 부를 때마다 는다.
TEST(StateTreeLinkedAsset_ListenerRemoved) {
    constexpr uint32 Rounds = 3;
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    uint32 heard = 0;
    CallbackOf binder([&heard](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                               TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            CHECK(context.BindDelegate(
                DelegatesOf(context, node).listener,
                StateTreeDelegateCallback::CreateLambda(
                    [&heard](StateTreeExecutionContext&) noexcept { ++heard; })));
        }
    });
    Speaker speaker;
    speaker.speaks = true;
    tree.Use(tree.asset);
    const Guid source = tree.Add(ObjectHandle{}, "Source", &speaker);
    const Guid target = tree.Add(ObjectHandle{}, "Binder", &binder);
    REQUIRE(source != Guid{} && target != Guid{} && tree.Listen(source, "first", target));
    AssetRun run(tree);
    REQUIRE(run.started);
    for (uint32 round = 0; round < Rounds; ++round) {
        heard = 0;
        CHECK(run.Ticks("Root.Call.Fight.X"));
        CHECK(heard == 1);
        run.context.RequestTransition(StateIn(*run.data.Template(), "B"));
        REQUIRE(run.Ticks("Root.B") && run.Ticks("Root.Call.Fight.X"));
    }

    CHECK(run.Stops());
}

// 부른 에셋 안의 지연 전환은 그 상태가 사는 동안만 세고, 다 되면 그 에셋의 상태로 간다.
TEST(StateTreeLinkedAsset_Delay) {
    for (const bool leaves : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle delayed = tree.Goto(tree.x, Trigger::OnTick, tree.y);
        REQUIRE(!delayed.IsNull());
        tree.Get<StateTreeTransition>(delayed)->delayTransition = true;
        tree.Get<StateTreeTransition>(delayed)->delayDuration = Delay;
        AssetRun run(tree);
        REQUIRE(run.started && run.Ticks("Root.Call.Fight.X"));
        CHECK(run.data.DelayedTransitions().Size() == 1);
        if (leaves) {
            run.context.RequestTransition(StateIn(*run.data.Template(), "B"));
            CHECK(run.Ticks("Root.B"));
            CHECK(run.data.DelayedTransitions().IsEmpty());
        } else {
            CHECK(run.Ticks("Root.Call.Fight.X"));
            CHECK(run.Ticks("Root.Call.Fight.Y"));
        }

        CHECK(run.Stops());
    }
}

// event 대기열은 모든 에셋이 함께 쓴다. 부른 에셋의 상태가 요구하는 event도 고를 때 본다.
TEST(StateTreeLinkedAsset_Events) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!OnEvent(tree, tree.root, tree.b, EventDesc(tree.game)).IsNull());
    tree.Use(tree.asset);
    REQUIRE(RequireEvent(tree, tree.x, EventDesc(tree.mode)));
    REQUIRE(!OnEvent(tree, tree.y, tree.x, EventDesc(tree.mode, Guid{}, false)).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Fight.Y"));
    // 더 깊은 에셋이 먼저 소비한다.
    REQUIRE(run.context.SendEvent(TagOf(tree.mode)));
    CHECK(run.Ticks("Root.Call.Fight.X"));
    REQUIRE(run.context.SendEvent(TagOf(tree.game)));
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// 부른 에셋의 전역 노드에서 만든 약한 문맥은 그 에셋이 도는 동안만 유효하고, 요청과 끝내기도 그
// 에셋의 것이다.
TEST(StateTreeLinkedAsset_WeakContext) {
    for (const bool finishes : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
        Keeper keeper;
        tree.Get<ProbeTask>(tree.ag)->callback = &keeper;
        AssetRun run(tree);
        REQUIRE(run.started);
        const StateTreeWeakExecutionContext weak = keeper.weak;
        CHECK(weak.IsValid());
        if (finishes) {
            // 갱신 밖에서 끝난 전역도 부른 상태를 끝낸다.
            CHECK(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
            CHECK(run.Ticks("Root.B"));
            CHECK(!weak.IsValid());
        } else {
            CHECK(weak.RequestTransition(StateIn(*run.asset, "Y")));
            CHECK(run.Ticks("Root.Call.Fight.Y"));
            CHECK(weak.IsValid());
        }

        CHECK(run.Stops());
        CHECK(!weak.IsValid());
        keeper.weak = {};
    }
}

// 재워도 되는지는 첫 에셋의 스키마가 정하고, 도는 까닭은 부른 에셋의 노드도 본다.
TEST(StateTreeLinkedAsset_ScheduledTick) {
    for (const bool ticks : {false, true}) {
        AssetScene tree;
        REQUIRE(tree.Ready());
        tree.scene.Schema(tree.host)->allowScheduledTick = true;
        const ObjectHandle root = tree.Root("Root");
        const ObjectHandle call = tree.CallAsset(root, "Call", tree.asset);
        const ObjectHandle quiet = tree.Task(call, "CT");
        tree.Use(tree.asset);
        REQUIRE(!tree.Root("Fight").IsNull());
        const ObjectHandle global = tree.Task(ObjectHandle{}, "AG");
        REQUIRE(!quiet.IsNull() && !global.IsNull());
        tree.Get<ProbeTask>(quiet)->shouldCallTick = false;
        tree.Get<ProbeTask>(global)->shouldCallTick = ticks;
        AssetRun run(tree);
        REQUIRE(run.started);
        CHECK(run.context.NextScheduledTick() ==
              (ticks ? StateTreeScheduledTick::EveryFrame(StateTreeTickReason::TaskTicking)
                     : StateTreeScheduledTick::Sleeping()));
        CHECK(run.Stops());
    }
}

// 실행 runtime data는 에셋마다 한 벌이고, 닫았다 다시 불러도 이어 쓴다.
TEST(StateTreeLinkedAsset_RuntimeData) {
    AssetTree tree;
    REQUIRE(tree.ready);
    ProbeExecutionRuntimeData runtime;
    runtime.count = FirstCount;
    ProbeTask* const task = tree.Get<ProbeTask>(tree.ag);
    task->runtimeDefaults = StateTreeInstanceDefaults::Of(runtime);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    const StateTreeIndex16 index =
        state_tree_binding_test::NodeOf(*run.asset, task->id).ExecutionRuntimeIndex();
    const auto count = [&]() noexcept {
        const auto* const value = static_cast<const ProbeExecutionRuntimeData*>(
            run.data.GetMutableExecutionRuntime(*run.asset, index));
        return value != nullptr ? value->count : -1;
    };
    // EnterState 하나를 셌다.
    CHECK(count() == FirstCount + 1);
    CHECK(run.data.GetMutableExecutionRuntime(index) == nullptr);
    // Tick과 ExitState를 센다. 닫힌 뒤에도 남는다.
    REQUIRE(run.Ticks("Root.B"));
    const int32 closed = count();
    CHECK(closed > FirstCount + 1);
    REQUIRE(run.Ticks("Root.Call.Fight.X"));
    CHECK(count() == closed + 1);
    CHECK(run.Stops());
    CHECK(count() == -1);
}

// 부른 에셋의 노드는 부른 상태의 매개변수를 자기 전역 매개변수로 읽는다: 에셋의 기본값, override,
// binding. 고르는 동안의 condition과 전역 노드도 같은 값을 본다.
TEST(StateTreeLinkedAsset_GlobalParameters) {
    enum class Case : uint8 {
        Default,
        Override,
        Binding
    };

    for (const Case item : {Case::Default, Case::Override, Case::Binding}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.Use(tree.asset);
        const Guid globals = AddGlobals(tree, AssetValue);
        const ObjectHandle condition = tree.EnterCondition(tree.x, "XC", true);
        REQUIRE(globals != Guid{} && !condition.IsNull());
        REQUIRE(FeedNode(tree, globals, IdOf<ProbeCondition>(tree, condition)));
        REQUIRE(FeedNode(tree, globals, IdOf<ProbeTask>(tree, tree.ag)));
        REQUIRE(FeedNode(tree, globals, IdOf<ProbeTask>(tree, tree.xt)));
        tree.Use(tree.host);
        const Guid hostGlobals = AddGlobals(tree, HostValue);
        if (item != Case::Default) {
            const Guid own = AddParameters(tree, tree.call, OwnValue);
            REQUIRE(own != Guid{} && Override(tree, tree.call, ValueId));
            if (item == Case::Binding) {
                REQUIRE(FeedParameters(tree, hostGlobals, own));
                tree.Get<StateTreeState>(tree.call)->copyParameterBindingsOnTick = true;
            }
        }

        const int32 expected = item == Case::Default    ? AssetValue
                               : item == Case::Override ? OwnValue
                                                        : HostValue;
        AssetRun run(tree);
        REQUIRE(run.started && run.ActiveIs("Root.Call.Fight.X"));
        CHECK(tree.log.Find("AG", TestCall::EnterState).value == expected);
        CHECK(tree.log.Find("XC", TestCall::TestCondition).value == expected);
        CHECK(tree.log.Find("XT", TestCall::EnterState).value == expected);
        // GlobalParameters와 SetGlobalParameters는 첫 에셋의 것이다.
        CHECK(ValueOf(run.data.GlobalParameters()) == HostValue);
        PropertyBag changed;
        REQUIRE(MakeValueBag(tree, ChangedValue, changed));
        REQUIRE(run.context.SetGlobalParameters(changed));
        CHECK(run.Ticks("Root.Call.Fight.X"));
        CHECK(ActiveValue(run, "Call") == (item == Case::Binding ? ChangedValue : expected));
        CHECK(run.Stops());
    }
}

// 부른 에셋의 노드가 전역 매개변수를 ref로 쓰면 부른 상태의 값이 바뀌고 첫 에셋의 것은 그대로다.
TEST(StateTreeLinkedAsset_WriteParameters) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(AddGlobals(tree, HostValue) != Guid{});
    PropertyRefData refs;
    bool wrote = false;
    CallbackOf writer([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            wrote = context.InstanceDataAs<PropertyRefData>(node)
                        ->count.TryWrite(context, WrittenValue)
                        .IsOk();
        }
    });
    tree.Use(tree.asset);
    const Guid globals = AddGlobals(tree, AssetValue);
    const Guid task = AddRefTask(tree, tree.fightState, "Writer", refs, &writer);
    REQUIRE(globals != Guid{} && task != Guid{});
    REQUIRE(state_tree_parameter_test::Link(tree, globals, state_tree_parameter_test::BagValue(),
                                            task, FieldSegment<PropertyRefData>(tree, "count")));
    REQUIRE(FeedNode(tree, globals, IdOf<ProbeTask>(tree, tree.xt)));
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(wrote);
    CHECK(tree.log.Find("XT", TestCall::EnterState).value == WrittenValue);
    CHECK(ActiveValue(run, "Call") == WrittenValue);
    CHECK(ValueOf(run.data.GlobalParameters()) == HostValue);
    CHECK(run.Stops());
}

// 부른 에셋의 자리는 template을 함께 줘야 읽는다. 돌지 않으면 없다.
TEST(StateTreeLinkedAsset_ReadSlots) {
    AssetTree tree;
    REQUIRE(tree.ready);
    AssetRun run(tree);
    REQUIRE(run.started);
    const auto valueOf = [&](ObjectHandle task) noexcept {
        const StateTreeRuntimeNode& node =
            state_tree_binding_test::NodeOf(*run.asset, IdOf<ProbeTask>(tree, task));
        const auto* const value = static_cast<const state_tree_fixture::TestTaskInstanceData*>(
            run.data.GetMutable(*run.asset, node.InstanceDataHandle()));
        return value != nullptr ? value->value : -1;
    };
    const int32 global = valueOf(tree.ag);
    const int32 active = valueOf(tree.xt);
    CHECK(global != -1 && active != -1 && valueOf(tree.yt) == -1);
    CHECK(run.Ticks("Root.Call.Fight.X"));
    CHECK(valueOf(tree.ag) == global + 1 && valueOf(tree.xt) == active + 1);
    CHECK(run.Stops());
    CHECK(valueOf(tree.ag) == -1 && valueOf(tree.xt) == -1);
}

} // namespace state_tree_linked_asset_signal_tests_file

} // namespace rocks::test
