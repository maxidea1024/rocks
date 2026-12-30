#include "StateTreeNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>
#include <StateTree/Tasks/StateTreeDelayTask.generated.h>
#include <StateTree/Tasks/StateTreeDelayTask.h>

// Delay task의 시험이다(Docs/Design/StateTree 11.15절, SR5c1).
namespace rocks::test {

namespace state_tree_delay_task_tests_file {

namespace {

using namespace state_tree_node_test;
using Scheduled = StateTreeScheduledTick;

constexpr const char* FiniteError =
    "State Tree ({Asset}) node ({Node}) needs a finite duration, but got {Duration} with "
    "deviation {Deviation}";
constexpr uint64 Seed = 77;
constexpr uint32 RepeatCount = 64;
constexpr uint64 PackageTreeId = 5;

// Root의 자식 A가 Delay task를 가지고, 끝나면 B로 간다. B의 task는 Tick을 바라지 않는다.
struct DelayTree : ExecScene {
    DelayTree() noexcept : ExecScene(1) {
        scene.Schema(tree)->allowScheduledTick = true;
        const ObjectHandle root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        node = scene.Node<StateTreeDelayTask>(tree, "D");
        const ObjectHandle quiet = Task(b, "BT");
        ready = scene.registered && !quiet.IsNull() && scene.AddTask(a, node) &&
                !Goto(a, StateTreeTransitionTrigger::OnStateSucceeded, b).IsNull();
        if (ready) {
            Get<ProbeTask>(quiet)->shouldCallTick = false;
        }
    }

    StateTreeDelayTaskInstanceData& Data() noexcept {
        return Get<StateTreeDelayTask>(node)->instance;
    }

    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle node;
    bool ready = false;
};

struct DelayRun : ExecRun {
    explicit DelayRun(DelayTree& tree) noexcept : ExecRun(tree.Build(), tree.scene.env.allocator) {
    }

    bool Start(uint64 seed = Seed) noexcept {
        StateTreeStartParameters parameters;
        parameters.randomSeed = seed;
        return ready && context.Start(parameters) == StateTreeRunStatus::Running;
    }

    // 다음에 깰 때까지의 시간이다. 시간을 기다리는 것이 아니면 -1이다.
    float Wait() const noexcept {
        const Scheduled next = context.NextScheduledTick();
        return next.IsAfter() ? next.Seconds() : -1.0f;
    }

    bool TickTo(float seconds, StringView path) noexcept {
        return context.Tick(seconds) == StateTreeRunStatus::Running && ActiveIs(path);
    }
};

} // namespace

// 정한 시간이 지난 Tick에 끝난다. 그동안 남은 시간만큼 잔다.
TEST(StateTreeDelayTask_Finishes) {
    DelayTree tree;
    REQUIRE(tree.ready);
    tree.Data().duration = 1.0f;
    DelayRun run(tree);
    REQUIRE(run.Start() && run.ActiveIs("Root.A"));
    CHECK(run.Wait() == 1.0f);
    CHECK(run.TickTo(0.75f, "Root.A"));
    CHECK(run.Wait() == 0.25f);
    CHECK(run.TickTo(0.25f, "Root.B"));
    // 요청이 남지 않는다.
    CHECK(run.context.NextScheduledTick().IsSleep());
}

// 0초도 다음 Tick에 끝난다.
TEST(StateTreeDelayTask_Zero) {
    DelayTree tree;
    REQUIRE(tree.ready);
    tree.Data().duration = 0.0f;
    DelayRun run(tree);
    REQUIRE(run.Start() && run.ActiveIs("Root.A"));
    CHECK(run.context.NextScheduledTick().IsNextFrame());
    CHECK(run.TickTo(0.0f, "Root.B"));
}

// 편차 안에서 뽑고, seed가 같으면 같은 시간이다. 편차가 시간보다 커도 음수가 되지 않는다.
TEST(StateTreeDelayTask_Deviation) {
    DelayTree tree;
    REQUIRE(tree.ready);
    tree.Data().duration = 1.0f;
    tree.Data().randomDeviation = 3.0f;
    DelayRun run(tree);
    float shortest = 4.0f;
    float longest = 0.0f;
    for (uint32 index = 0; index < RepeatCount; ++index) {
        REQUIRE(run.Start(Seed + index));
        const float wait = run.Wait();
        RandomStream expected(Seed + index);
        CHECK(wait == 4.0f * expected.NextFloat01());
        shortest = math::Min(shortest, wait);
        longest = math::Max(longest, wait);
    }

    // [0, 4)의 양쪽이 나온다.
    CHECK(shortest > 0.0f && shortest < 1.0f && longest > 3.0f && longest < 4.0f);
}

// 다시 들어가면 새로 뽑는다. 편차가 없어도 난수를 한 번 쓴다.
TEST(StateTreeDelayTask_Reenter) {
    for (const float deviation : {0.0f, 0.5f}) {
        DelayTree tree;
        REQUIRE(tree.ready &&
                !tree.Goto(tree.b, StateTreeTransitionTrigger::OnTick, tree.a).IsNull());
        tree.Data().duration = 1.0f;
        tree.Data().randomDeviation = deviation;
        DelayRun run(tree);
        REQUIRE(run.Start());
        RandomStream expected(Seed);
        CHECK(run.Wait() == 1.0f - deviation + 2.0f * deviation * expected.NextFloat01());
        CHECK(run.TickTo(2.0f, "Root.B"));
        CHECK(run.TickTo(0.0f, "Root.A"));
        CHECK(run.Wait() == 1.0f - deviation + 2.0f * deviation * expected.NextFloat01());
        CHECK(run.context.Random().NextUInt32() == expected.NextUInt32());
    }
}

TEST(StateTreeDelayTask_RunForever) {
    DelayTree tree;
    REQUIRE(tree.ready);
    tree.Data().runForever = true;
    tree.Data().duration = 0.5f;
    DelayRun run(tree);
    REQUIRE(run.Start());
    CHECK(run.context.NextScheduledTick().IsSleep());
    CHECK(run.TickTo(10.0f, "Root.A"));
}

// 끝나기 전에 나가면 요청을 지운다.
TEST(StateTreeDelayTask_ExitRemovesRequest) {
    DelayTree tree;
    REQUIRE(tree.ready);
    tree.Data().duration = 10.0f;
    DelayRun run(tree);
    REQUIRE(run.Start() && run.Wait() == 10.0f);
    run.context.RequestTransition(state_tree_exec_test::StateNamed(*run.data.Template(), "B"));
    CHECK(run.TickTo(1.0f, "Root.B"));
    CHECK(run.context.NextScheduledTick().IsSleep());
}

TEST(StateTreeDelayTask_NotFinite) {
    const float infinity = platform::PlatformMath::Infinity<float>();
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float largest = NumericLimits<float>::Max();
    const float values[][2] = {
        {nan, 0.0f}, {infinity, 0.0f}, {1.0f, nan}, {1.0f, infinity}, {largest, largest}};
    for (const float (&value)[2] : values) {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        DelayTree tree;
        REQUIRE(tree.ready);
        tree.Data().duration = value[0];
        tree.Data().randomDeviation = value[1];
        DelayRun run(tree);
        REQUIRE(run.ready);
        static_cast<void>(run.context.Start());
        CHECK(logs.Count(LogLevel::Error, FiniteError) == 1);
        CHECK(run.context.LastTickStatus() == StateTreeRunStatus::Failed);
    }
}

TEST(StateTreeDelayTask_PackageRoundTrip) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(PackageTreeId);
    const ObjectHandle state = scene.State(tree, "Root");
    const ObjectHandle node = scene.Node<StateTreeDelayTask>(tree, "D");
    REQUIRE(scene.AddRoot(tree, state) && scene.AddTask(state, node));
    StateTreeDelayTaskInstanceData& source = scene.Get<StateTreeDelayTask>(node)->instance;
    source.duration = 2.5f;
    source.randomDeviation = 0.75f;
    source.runForever = true;
    source.remainingTime = 9.0f;
    RootRef<Object> root;
    const StateTreeState* const loadedState = ReloadRootState(scene, root);
    REQUIRE(loadedState != nullptr && loadedState->tasks.Size() == 1);
    const auto* const loaded =
        asset_test::Pointer<StateTreeDelayTask>(*scene.env.target, loadedState->tasks[0]);
    REQUIRE(loaded != nullptr);
    CHECK(loaded->instance.duration == 2.5f && loaded->instance.randomDeviation == 0.75f);
    CHECK(loaded->instance.runForever);
    // 진행 상태는 저장하지 않는다.
    CHECK(loaded->instance.remainingTime == 0.0f);
}

} // namespace state_tree_delay_task_tests_file

} // namespace rocks::test
