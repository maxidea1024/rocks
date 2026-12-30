#include "StateTreeBindingTestSupport.h"
#include "StateTreeCompileMessages.h"
#include "StateTreeRunParallelTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.generated.h>

// 나란히 도는 tree의 매개변수에 거는 binding의 시험이다(Docs/Design/StateTree 11.18절, SR5c3). UE
// CopyInstanceDataOnTick·CopyInstanceDataOnExitState를 옮겼다.
namespace rocks::test {

namespace state_tree_run_parallel_binding_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::BagValue;
using state_tree_parameter_test::MakeValueBag;

constexpr int32 FirstValue = 5;
constexpr int32 SecondValue = 6;
constexpr int32 ThirdValue = 7;

// host의 전역 Value를 P의 매개변수 Value에 잇는다.
struct BoundTree : ValueTree {
    explicit BoundTree(bool overridden = true) noexcept : ValueTree(overridden) {
        globals = AddGlobals(*this, FirstValue);
        ready = ready && globals != Guid{} && Bind();
    }

    // P의 instance에 든 매개변수 묶음이다.
    StateTreeBindingSegment ParametersSegment() noexcept {
        return state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
            scene, GeneratedType<StateTreeRunParallelStateTreeTaskInstanceData>::Id(),
            "parameters"));
    }

    bool Bind() noexcept {
        const StateTreeBindingSegment source = BagValue();
        const StateTreeBindingSegment target[] = {ParametersSegment(), BagValue()};
        return state_tree_binding_test::Bind(
            scene, host, globals, Span<const StateTreeBindingSegment>(&source, 1),
            state_tree_parameter_test::IdOf<ParallelTask>(*this, p),
            Span<const StateTreeBindingSegment>(target));
    }

    Guid globals;
};

bool SetHostValue(BoundTree& tree, AssetRun& run, int32 value) noexcept {
    PropertyBag bag;
    return MakeValueBag(tree, value, bag) && run.context.SetGlobalParameters(bag).IsOk();
}

} // namespace

// 들어갈 때는 늘 읽는다. 도는 동안과 나갈 때는 켠 것만 읽는다.
TEST(StateTreeRunParallelBinding_CopyTimes) {
    for (const bool onTick : {false, true}) {
        for (const bool onExit : {false, true}) {
            BoundTree tree;
            REQUIRE(tree.ready);
            tree.Get<ParallelTask>(tree.p)->copyParametersOnTick = onTick;
            tree.Get<ParallelTask>(tree.p)->copyParametersOnExitState = onExit;
            AssetRun run(tree);
            REQUIRE(run.started);
            CHECK(ValuesAre(tree.log, "FT", TestCall::EnterState, FirstValue));
            REQUIRE(SetHostValue(tree, run, SecondValue));
            CHECK(run.Ticks("Root.A"));
            const int32 ticked = onTick ? SecondValue : FirstValue;
            // probe task의 Tick은 value에 1을 더한 뒤 적는다.
            CHECK(ValuesAre(tree.log, "FT", TestCall::Tick, ticked + 1));
            REQUIRE(SetHostValue(tree, run, ThirdValue));
            CHECK(run.Stops());
            CHECK(ValuesAre(tree.log, "FT", TestCall::ExitState, onExit ? ThirdValue : ticked));
        }
    }
}

// override로 부른 tree의 매개변수는 그 항목의 것이다. 같은 에셋이어도 옮기지 않는다(SRD109).
TEST(StateTreeRunParallelBinding_OverrideKeepsItsValues) {
    BoundTree tree;
    REQUIRE(tree.ready);
    ParallelTask& task = *tree.Get<ParallelTask>(tree.p);
    task.copyParametersOnTick = true;
    task.copyParametersOnExitState = true;
    task.stateTreeOverrideTag.id = tree.fight;
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    StateTreeLinkedOverride entry;
    entry.stateTag.id = tree.fight;
    entry.asset = tree.asset;
    REQUIRE(run.ready && run.data.SetLinkedOverrides(tree.scene.registry.Types(), {&entry, 1}));
    REQUIRE(run.Starts());
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Stops());
    CHECK(ValuesAre(tree.log, "FT", TestCall::EnterState, ValueTreeAssetValue));
    CHECK(ValuesAre(tree.log, "FT", TestCall::Tick, ValueTreeAssetValue + 1));
    CHECK(ValuesAre(tree.log, "FT", TestCall::ExitState, ValueTreeAssetValue));
}

// 묶음 안의 값은 소스도 된다. A의 task가 P가 받은 값을 읽는다.
TEST(StateTreeRunParallelBinding_ReadsFromParameters) {
    BoundTree tree;
    REQUIRE(tree.ready);
    const StateTreeBindingSegment source[] = {tree.ParametersSegment(), BagValue()};
    const StateTreeBindingSegment target = state_tree_parameter_test::ProbeField(tree, "value");
    REQUIRE(state_tree_binding_test::Bind(
        tree.scene, tree.host, state_tree_parameter_test::IdOf<ParallelTask>(tree, tree.p),
        Span<const StateTreeBindingSegment>(source),
        state_tree_parameter_test::IdOf<ProbeTask>(tree, tree.at),
        Span<const StateTreeBindingSegment>(&target, 1)));
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(ValuesAre(tree.log, "AT", TestCall::EnterState, FirstValue));
    CHECK(run.Stops());
}

// 바꾸기로 하지 않은 매개변수는 instance에 없어 이을 수 없다.
TEST(StateTreeRunParallelBinding_NotOverridden) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    BoundTree tree(false);
    REQUIRE(tree.ready);
    const auto built = tree.scene.Build(tree.host);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::PathFailedTemplate) == 1);
}

// 묶음 안의 경로도 이름으로 알린다.
TEST(StateTreeRunParallelBinding_BoundTwice) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    BoundTree tree;
    REQUIRE(tree.ready && tree.Bind());
    REQUIRE(!tree.scene.Build(tree.host));
    CHECK(logs.Count(LogLevel::Error, state_tree_test::BoundTwiceTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "property parameters.Value is bound twice") == 1);
}

} // namespace state_tree_run_parallel_binding_tests_file

} // namespace rocks::test
