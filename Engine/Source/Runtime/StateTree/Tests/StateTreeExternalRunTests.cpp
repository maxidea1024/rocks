#include "StateTreeRunParallelTestSupport.h"

#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>

// 갱신 밖 약한 문맥의 일이 끝난 알림의 시험이다(Docs/Design/StateTree 12.9절, SR6e).
namespace rocks::test {

namespace state_tree_external_run_tests_file {

namespace {

using namespace state_tree_exec_test;
using state_tree_fixture::PropertyRefCallback;

// 알림을 세고, 바라면 받은 자리에서 instance data를 비운다.
class FinishCounter final : public StateTreeTickScheduler {
public:
    void ScheduleNextTick(StateTreeTickReason) noexcept override {
    }

    void OnExternalRunFinished() noexcept override {
        ++count;
        if (resets != nullptr) {
            resets->Reset();
        }
    }

    uint32 count = 0;
    StateTreeInstanceData* resets = nullptr;
};

// 들어갈 때 약한 문맥을 남기고, Tick 안에서 그것을 한 번 쓴다.
class WeakUser final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
              TestCall call) noexcept override {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        } else if (call == TestCall::Tick) {
            CHECK(weak.Run([](StateTreeExecutionContext&) noexcept {}));
        }
    }

    StateTreeWeakExecutionContext weak;
};

} // namespace

// 겹친 일의 가장 바깥 것이 끝날 때 한 번 부른다. 갱신 안의 일은 알리지 않는다.
TEST(StateTreeExternalRun_NotifiesOnce) {
    ExecScene scene(1);
    WeakUser user;
    ProbeTask* const task = scene.Get<ProbeTask>(scene.Task(scene.Root("Root"), "T"));
    REQUIRE(task != nullptr);
    task->callback = &user;
    FinishCounter counter;
    ExecRun run(scene.Build(), scene.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetTickScheduler(&counter);
    REQUIRE(run.context.Start() == StateTreeRunStatus::Running);
    REQUIRE(run.context.Tick(0.1f) == StateTreeRunStatus::Running);
    CHECK(scene.log.Count("T", TestCall::Tick) == 1 && counter.count == 0);

    CHECK(user.weak.Run([&](StateTreeExecutionContext&) noexcept {
        CHECK(user.weak.Run([](StateTreeExecutionContext&) noexcept {}));
        CHECK(counter.count == 0);
    }));
    CHECK(counter.count == 1);

    // 받는 쪽은 instance data를 비워도 된다.
    counter.resets = &run.data;
    CHECK(user.weak.Run([](StateTreeExecutionContext&) noexcept {}));
    CHECK(counter.count == 2 && !user.weak.IsValid());
    CHECK(!user.weak.Run([](StateTreeExecutionContext&) noexcept {}) && counter.count == 2);
}

// 나란히 도는 tree의 노드가 한 일은 맨 위 실행에 알린다.
TEST(StateTreeExternalRun_ParallelTreeNotifiesTheRoot) {
    state_tree_run_parallel_test::ParallelTree tree;
    state_tree_run_parallel_test::Keeper keeper;
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.xt)->callback = &keeper;
    state_tree_linked_asset_test::AssetRun run(tree);
    REQUIRE(run.started && keeper.weak.IsValid());
    FinishCounter counter;
    run.data.SetTickScheduler(&counter);
    CHECK(keeper.weak.Run([&](StateTreeExecutionContext&) noexcept { CHECK(counter.count == 0); }));
    CHECK(counter.count == 1);
    CHECK(run.Stops());
}

} // namespace state_tree_external_run_tests_file

} // namespace rocks::test
