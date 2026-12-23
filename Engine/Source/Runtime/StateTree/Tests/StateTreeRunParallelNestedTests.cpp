#include "StateTreeRunParallelTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeExternalDataCollector.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>

// 나란히 도는 tree가 여러 겹이거나 다른 자리(전역 task·연결 에셋)에 있을 때와, 그 노드의 약한
// 문맥으로 부모를 건드릴 때의 시험이다(Docs/Design/StateTree 11.16·11.17절, SR5c2).
namespace rocks::test {

namespace state_tree_run_parallel_nested_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using state_tree_fixture::ProbeStopPoint;
using state_tree_fixture::TestExternalDataTask;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* RunningError =
    "State Tree ({Asset}) node ({Node}) can't run parallel tree '{Target}': it is already running";
constexpr const char* CantStopError =
    "State Tree ({Asset}) node ({Node}) can't stop parallel tree '{Target}'. It is removed without "
    "exiting its states";
constexpr const char* StartUpdatingError =
    "State Tree ({Asset}) can't be started while it is updating";
constexpr const char* TickUpdatingError =
    "State Tree ({Asset}) can't be ticked while it is updating";

// host → asset → third 세 겹이다. third: Bow{I[IT], J[JT]}.
struct ThreeTrees : ParallelTree {
    ThreeTrees() noexcept {
        third = scene.Tree(3);
        Use(third);
        const ObjectHandle bow = Root("Bow");
        i = Child(bow, "I");
        j = Child(bow, "J");
        it = Task(i, "IT");
        jt = Task(j, "JT");
        Use(asset);
        const ObjectHandle inner = AddParallel(*this, x, "Q", third);
        Use(host);
        ready = ready && !it.IsNull() && !jt.IsNull() && !inner.IsNull();
    }

    ObjectHandle i;
    ObjectHandle j;
    ObjectHandle it;
    ObjectHandle jt;
};

// 정한 동안 수집에 실패한다.
class FailingCollector final : public StateTreeExternalDataCollector {
public:
    bool CollectExternalData(const StateTreeExecutionContext&, const StateTreeTemplate&,
                             Span<const StateTreeDataDesc>,
                             Span<StateTreeDataView>) noexcept override {
        return !fails;
    }

    bool fails = false;
};

} // namespace

// 맨 아래 tree가 판정에서 보낸 event도 맨 위 tree의 다음 판정까지 남는다.
TEST(StateTreeRunParallelNested_EventReachesTop) {
    ThreeTrees tree;
    SendOnCall send(tree.mode);
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.jt)->callback = &send;
    tree.Use(tree.third);
    REQUIRE(!tree.Goto(tree.i, Trigger::OnTick, tree.j).IsNull());
    tree.Use(tree.host);
    REQUIRE(!state_tree_event_test::OnEvent(tree, tree.a, tree.b,
                                            state_tree_event_test::EventDesc(tree.mode))
                 .IsNull());
    AssetRun run(tree);
    REQUIRE(run.started && tree.log.Count("IT", TestCall::EnterState) == 1);
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.log.Count("JT", TestCall::EnterState) == 1);
    CHECK(run.data.Events().Size() == 1);
    CHECK(run.Ticks("Root.B"));
    CHECK(!run.data.Events().HasEvents());
    CHECK(run.Stops() && Balanced(tree.log));
}

// 맨 아래 tree에 생긴 일이 맨 위까지 깨운다.
TEST(StateTreeRunParallelNested_WakesTop) {
    ThreeTrees tree;
    Keeper keeper;
    REQUIRE(tree.ready);
    tree.Sleepy();
    tree.scene.Schema(tree.third)->allowScheduledTick = true;
    tree.Get<ProbeTask>(tree.jt)->shouldCallTick = false;
    ProbeTask& probe = *tree.Get<ProbeTask>(tree.it);
    probe.shouldCallTick = false;
    probe.callback = &keeper;
    AssetRun run(tree);
    REQUIRE(run.started && run.context.NextScheduledTick().IsSleep());
    WakeCounter wakes;
    run.data.SetTickScheduler(&wakes);
    CHECK(keeper.weak.FinishTask(StateTreeFinishTaskType::Succeeded));
    CHECK(wakes.count == 1 && run.context.NextScheduledTick().IsNextFrame());
    CHECK(run.Stops());
}

// 판정 뒤의 나가기와 미룬 Stop의 나가기에서 보낸 event도 남는다.
TEST(StateTreeRunParallelNested_EventsSentWhileLeaving) {
    for (const bool stops : {false, true}) {
        ParallelTree tree;
        SendOnCall send(tree.mode, TestCall::ExitState);
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(stops ? tree.yt : tree.xt)->callback = &send;
        if (stops) {
            tree.Get<ProbeTask>(tree.yt)->stopIn = ProbeStopPoint::EnterState;
        }

        tree.Use(tree.asset);
        REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
        tree.Use(tree.host);
        AssetRun run(tree);
        REQUIRE(run.started && run.context.Tick(Step) == Status::Running);
        CHECK(tree.log.Count(stops ? "YT" : "XT", TestCall::ExitState) == 1);
        CHECK(run.data.Events().Size() == 1);
        CHECK(run.Stops() && Balanced(tree.log));
    }
}

// 전역 task도, 연결 에셋 안의 task도 다른 tree를 나란히 돌린다.
TEST(StateTreeRunParallelNested_OtherPlaces) {
    for (const bool linked : {false, true}) {
        ThreeTrees tree;
        REQUIRE(tree.ready);
        tree.Get<ParallelTask>(tree.p)->taskEnabled = false;
        const ObjectHandle added = linked ? tree.CallAsset(tree.a, "Call", tree.asset)
                                          : AddParallel(tree, ObjectHandle{}, "GP", tree.asset);
        REQUIRE(!added.IsNull());
        AssetRun run(tree);
        REQUIRE(run.started);
        CHECK(tree.log.Count("XT", TestCall::EnterState) == 1);
        CHECK(tree.log.Count("IT", TestCall::EnterState) == 1);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(tree.log.Count("IT", TestCall::Tick) == 1);
        CHECK(run.Stops() && Balanced(tree.log));
    }
}

// override가 자기 위의 에셋을 가리켜도 되부르기로 막는다.
TEST(StateTreeRunParallelNested_OverrideRecursion) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ParallelTree tree;
    REQUIRE(tree.ready);
    tree.Get<ParallelTask>(tree.p)->stateTreeOverrideTag.id = tree.fight;
    const AssetTemplates templates(tree);
    AssetRun run(templates, tree, tree.scene.env.allocator);
    StateTreeLinkedOverride entry;
    entry.stateTag.id = tree.fight;
    entry.asset = tree.host;
    REQUIRE(run.ready && run.data.AddLinkedTemplate(templates.host));
    REQUIRE(run.data.SetLinkedOverrides(tree.scene.registry.Types(), {&entry, 1}));
    REQUIRE(run.Starts());
    CHECK(logs.Count(LogLevel::Error, RunningError) == 1);
    CHECK(run.context.LastTickStatus() == Status::Failed);
    CHECK(run.Stops());
}

// 갱신 밖에서 도는 자식의 콜백이 부모를 멈추면 다음 Tick으로 미룬다. 다시 시작하거나 Tick할 수는
// 없다. 자식이 도는 도중에 사라지지 않는다(SRD72).
TEST(StateTreeRunParallelNested_WeakRunTouchesParent) {
    enum class Case : uint8 {
        Stop,
        Start,
        Tick
    };

    for (const Case item : {Case::Stop, Case::Start, Case::Tick}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ThreeTrees tree;
        Keeper keeper;
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(tree.it)->callback = &keeper;
        AssetRun run(tree);
        REQUIRE(run.started);
        Status status = Status::Unset;
        const bool ran = keeper.weak.Run([&](StateTreeExecutionContext&) noexcept {
            // 겹친 Run이 끝나도 바깥 Run의 표시는 남는다.
            CHECK(keeper.weak.Run([](StateTreeExecutionContext&) noexcept {}));
            switch (item) {
            case Case::Stop:
                status = run.context.Stop();
                break;
            case Case::Start:
                status = run.context.Start();
                break;
            case Case::Tick:
                status = run.context.Tick(Step);
                break;
            }

            CHECK(tree.log.Count("IT", TestCall::ExitState) == 0);
        });
        CHECK(ran && keeper.weak.IsValid());
        CHECK(status == (item == Case::Stop ? Status::Running : Status::Failed));
        CHECK(logs.Count(LogLevel::Error, StartUpdatingError) == (item == Case::Start ? 1u : 0u));
        CHECK(logs.Count(LogLevel::Error, TickUpdatingError) == (item == Case::Tick ? 1u : 0u));
        CHECK(run.context.Tick(Step) == (item == Case::Stop ? Status::Stopped : Status::Running));
        CHECK(item == Case::Stop || run.Stops());
        CHECK(tree.log.Count("IT", TestCall::ExitState) == 1 && Balanced(tree.log));
        CHECK(!keeper.weak.IsValid());
    }
}

// 자식이 자기 약한 문맥으로 자신을 멈추면 부모의 다음 Tick에 끝난다.
TEST(StateTreeRunParallelNested_WeakRunStopsItself) {
    ParallelTree tree;
    Keeper keeper;
    REQUIRE(tree.ready && !tree.Goto(tree.root, Trigger::OnStateCompleted, tree.done).IsNull());
    tree.Sleepy();
    tree.Get<ProbeTask>(tree.xt)->callback = &keeper;
    AssetRun run(tree);
    REQUIRE(run.started && run.context.NextScheduledTick().IsSleep());
    CHECK(keeper.weak.Run([](StateTreeExecutionContext& context) noexcept {
        CHECK(context.Stop() == Status::Running);
    }));
    CHECK(run.context.NextScheduledTick().IsNextFrame());
    CHECK(run.Ticks("Done"));
    CHECK(tree.log.Count("XT", TestCall::ExitState) == 1);
    CHECK(run.Stops() && Balanced(tree.log));
}

// 자식의 외부 data를 모으지 못해 멈출 수 없으면 알리고 없앤다.
TEST(StateTreeRunParallelNested_StopFailure) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ParallelTree tree;
    tree.Use(tree.asset);
    const ObjectHandle task = tree.scene.Node<TestExternalDataTask>(tree.asset, "ET");
    REQUIRE(tree.ready && !task.IsNull() && tree.scene.AddTask(tree.x, task));
    auto& external = *tree.Get<TestExternalDataTask>(task);
    external.firstType = GeneratedType<state_tree_fixture::TestContextValue>::Id();
    external.firstRequirement = StateTreeExternalDataRequirement::Optional;
    tree.Use(tree.host);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    FailingCollector collector;
    run.context.SetExternalDataCollector(&collector);
    REQUIRE(run.Starts());
    collector.fails = true;
    CHECK(run.Stops());
    CHECK(logs.Count(LogLevel::Error, CantStopError) == 1);
    CHECK(tree.log.Count("XT", TestCall::ExitState) == 0);
    CHECK(tree.log.Count("AT", TestCall::ExitState) == 1);
}

} // namespace state_tree_run_parallel_nested_tests_file

} // namespace rocks::test
