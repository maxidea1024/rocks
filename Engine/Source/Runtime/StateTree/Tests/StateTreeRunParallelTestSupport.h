#pragma once

#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTask.generated.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTask.h>

// 나란히 도는 tree의 시험 공용 도움이다(Docs/Design/StateTree 11.17절, SR5c2).
namespace rocks::state_tree_run_parallel_test {

using namespace state_tree_linked_asset_test;
using state_tree_property_ref_test::CallbackOf;
using ParallelTask = StateTreeRunParallelStateTreeTask;

// 지금 에셋의 state(비면 전역)에 target을 나란히 돌리는 task를 더한다. target이 비면 에셋 없는
// task다.
inline ObjectHandle AddParallel(AssetScene& tree, ObjectHandle state, StringView name,
                                ObjectHandle target) noexcept {
    const ObjectHandle task = tree.scene.Node<ParallelTask>(tree.tree, name);
    ParallelTask* const data = tree.Get<ParallelTask>(task);
    if (data == nullptr) {
        return {};
    }

    const bool pointed =
        target.IsNull() ||
        asset_test::WithBorrow<ParallelTask>(
            tree.scene.registry, task, [&](ParallelTask& node) noexcept {
                return tree.scene.registry
                    .SetReference(tree.scene.access, task, node.stateTree.asset, target)
                    .IsOk();
            });
    const bool added = state.IsNull() ? tree.scene.Add(tree.tree, &StateTree::globalTasks, task)
                                      : tree.scene.AddTask(state, task);
    return pointed && added ? task : ObjectHandle{};
}

// 상태에 들어갈 때(또는 정한 콜백에서) event 하나를 보낸다.
class SendOnCall final : public PropertyRefCallback {
public:
    explicit SendOnCall(const Guid& tag, TestCall when = TestCall::EnterState) noexcept
        : tag_(tag), when_(when) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
              TestCall call) noexcept override {
        if (call == when_) {
            CHECK(context.SendEvent(state_tree_event_test::TagOf(tag_)));
        }
    }

private:
    Guid tag_;
    TestCall when_;
};

// 부모를 깨우라는 알림을 센다.
class WakeCounter final : public StateTreeTickScheduler {
public:
    void ScheduleNextTick(StateTreeTickReason) noexcept override {
        ++count;
    }

    uint32 count = 0;
};

// 노드가 상태에 들어갈 때의 약한 문맥과 난수를 남긴다.
class Keeper final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
              TestCall call) noexcept override {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
            random = context.Random().GetState();
        }
    }

    StateTreeWeakExecutionContext weak;
    RandomStreamState random;
};

// host: Root[P → asset, RT]{A[AT], B[BT]}, Done, Lost. asset: Fight[FT]{X[XT], Y[YT]}.
struct ParallelTree : AssetScene {
    ParallelTree() noexcept {
        root = Root("Root");
        p = AddParallel(*this, root, "P", asset);
        rt = Task(root, "RT");
        a = Child(root, "A");
        b = Child(root, "B");
        done = Root("Done");
        lost = Root("Lost");
        at = Task(a, "AT");
        bt = Task(b, "BT");
        ends = !Task(done, "DT").IsNull() && !Task(lost, "LT").IsNull();
        Use(asset);
        fightState = Root("Fight");
        x = Child(fightState, "X");
        y = Child(fightState, "Y");
        ft = Task(fightState, "FT");
        xt = Task(x, "XT");
        yt = Task(y, "YT");
        Use(host);
        ready = Ready() && !p.IsNull() && !rt.IsNull() && !at.IsNull() && !bt.IsNull() && ends &&
                !ft.IsNull() && !xt.IsNull() && !yt.IsNull();
    }

    // Root의 task가 끝나면 결과에 따라 Done이나 Lost로 간다.
    bool LeaveOnCompletion() noexcept {
        return !Goto(root, StateTreeTransitionTrigger::OnStateSucceeded, done).IsNull() &&
               !Goto(root, StateTreeTransitionTrigger::OnStateFailed, lost).IsNull();
    }

    // 두 에셋의 스키마가 자는 것을 허락하고 probe task가 tick을 바라지 않게 한다.
    void Sleepy() noexcept {
        for (const ObjectHandle target : {host, asset}) {
            scene.Schema(target)->allowScheduledTick = true;
        }

        for (const ObjectHandle task : {rt, at, bt, ft, xt, yt}) {
            Get<ProbeTask>(task)->shouldCallTick = false;
        }
    }

    ObjectHandle root;
    ObjectHandle p;
    ObjectHandle rt;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle done;
    ObjectHandle lost;
    ObjectHandle at;
    ObjectHandle bt;
    ObjectHandle fightState;
    ObjectHandle x;
    ObjectHandle y;
    ObjectHandle ft;
    ObjectHandle xt;
    ObjectHandle yt;
    bool ends = false;
    bool ready = false;
};

inline constexpr int32 ValueTreeAssetValue = 2;
inline constexpr int32 ValueTreeOwnValue = 10;

// asset의 전역 Value가 FT의 value가 되고, P가 Value를 ValueTreeOwnValue로 바꾸는 장면이다.
struct ValueTree : ParallelTree {
    explicit ValueTree(bool overridden) noexcept {
        Use(asset);
        const Guid globals = state_tree_parameter_test::AddGlobals(*this, ValueTreeAssetValue);
        ready = ready && globals != Guid{} &&
                state_tree_parameter_test::FeedNode(
                    *this, globals, state_tree_parameter_test::IdOf<ProbeTask>(*this, ft));
        Use(host);
        auto& reference = Get<ParallelTask>(p)->stateTree;
        ready = ready &&
                state_tree_parameter_test::MakeValueBag(*this, ValueTreeOwnValue,
                                                        reference.parameters) &&
                (!overridden || reference.parameterOverrides.TryPushBack(ValueId).IsOk());
    }
};

} // namespace rocks::state_tree_run_parallel_test
