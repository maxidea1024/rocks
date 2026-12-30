#include "BehaviorTreeStepTestSupport.h"

#include <Base/InitializerList.h>
#include <BehaviorTreeDebug/BehaviorTreeDebugger.h>
#include <BehaviorTreeDebug/BehaviorTreeRecorder.h>
#include <TestSupport/NFailAllocator.h>

// behavior tree의 기록기와 디버거 모델의 시험이다(Docs/Design/AiRuntime 17.3절·17.4절).
#if !ROCKS_BUILD_RELEASE
namespace rocks::test::ai_bt_run {

namespace ai_behavior_tree_recorder_tests_file {

namespace {

// 돌 때마다 단계가 둘(Quick, 끝) 생기는 트리다.
struct LoopingScene {
    LoopingScene() noexcept {
        const ObjectHandle tree = scene.Tree(1);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        const bool wasMade = scene.registered && scene.SetRoot(tree, root) &&
                             scene.AddChild(root, MakeTask(scene, tree, "Quick"));
        if (wasMade) {
            auto built = scene.Build(tree);
            if (built) {
                set = Move(built.Value());
            }
        }
    }

    ai_bt_test::TreeEnv scene;
    TreeSet set;
};

usize StepCount(const BehaviorTreeRecorder& recorder, ObjectHandle component) noexcept {
    const BehaviorTreeTimeline* const timeline = recorder.Find(component);
    return timeline != nullptr ? timeline->Steps().Size() : 0;
}

// component의 마지막 단계 번호다. 없으면 0이다.
uint64 LastNumber(const BehaviorTreeRecorder& recorder, ObjectHandle component) noexcept {
    const BehaviorTreeTimeline* const timeline = recorder.Find(component);
    return timeline != nullptr && !timeline->Steps().IsEmpty()
               ? timeline->Steps()[timeline->Steps().Size() - 1]->number
               : 0;
}

bool WaitForNumber(BtWorld& world, const BehaviorTreeRecorder& recorder, ObjectHandle component,
                   uint64 number) noexcept {
    return world.RunUntil([&]() noexcept { return LastNumber(recorder, component) >= number; });
}

// 보이는 단계와 트리다.
bool Shows(const BehaviorTreeDebugger& view, uint64 number, usize tree) noexcept {
    return view.Step() != nullptr && view.Step()->number == number && view.TreeIndex() == tree;
}

} // namespace

// 17.3절: component마다의 단계 수, 모두의 단계 수, component 수에 상한이 있다. 트리를 다시
// 시작하면 앞의 단계를 버리고, World가 끝난 뒤에도 읽는다.
TEST(BehaviorTreeRecorder_Limits) {
    LoopingScene trees;
    REQUIRE(trees.set);
    SystemAllocator allocator;

    BehaviorTreeRecorderOptions few;
    few.stepsPerComponent = 3;
    BehaviorTreeRecorder shortest(allocator, few);

    // 몫이 1이어도 MinStepsPerComponent는 남긴다.
    BehaviorTreeRecorderOptions shared;
    shared.totalSteps = 1;
    BehaviorTreeRecorder smallest(allocator, shared);

    BehaviorTreeRecorderOptions pair;
    pair.components = 2;
    BehaviorTreeRecorder two(allocator, pair);

    ObjectHandle first;
    ObjectHandle second;
    ObjectHandle third;
    {
        StepWorld world(allocator);
        REQUIRE(world.Start());
        for (BehaviorTreeRecorder* const recorder : {&shortest, &smallest, &two}) {
            REQUIRE(world.Listen(*recorder));
        }

        first = world.SpawnBrain();
        REQUIRE(world.StartTree(first, trees.set));
        REQUIRE(WaitForNumber(world, two, first, 20));
        CHECK(StepCount(two, first) >= 20);
        CHECK(StepCount(shortest, first) == 3);
        CHECK(StepCount(smallest, first) == BehaviorTreeRecorderOptions::MinStepsPerComponent);
        const auto kept = shortest.Find(first)->Steps();
        CHECK(kept[2]->number == LastNumber(two, first));
        CHECK(kept[0]->number + 2 == kept[2]->number);

        // 번호와 시각으로 찾는다.
        const BehaviorTreeTimeline& timeline = *shortest.Find(first);
        CHECK(timeline.Component() == first);
        const Optional<usize> middle = timeline.Find(kept[1]->number);
        REQUIRE(middle.HasValue());
        CHECK(*middle == 1);
        CHECK(!timeline.Find(kept[0]->number - 1).HasValue());
        CHECK(!timeline.FindAt(kept[0]->worldTime - 1.0).HasValue());
        const Optional<usize> latest = timeline.FindAt(kept[2]->worldTime + 1.0);
        REQUIRE(latest.HasValue());
        CHECK(*latest == 2);

        // 다시 시작했다.
        const uint64 before = LastNumber(two, first);
        world.StopTree(first, BtStopMode::Forced);
        REQUIRE(world.StartTree(first, trees.set));
        REQUIRE(WaitForNumber(world, two, first, before + 1));
        CHECK(two.Find(first)->Steps()[0]->run == 2);
        CHECK(two.Find(first)->Steps()[0]->number == before + 1);
        world.StopTree(first, BtStopMode::Forced);

        // 셋째가 오면 마지막 단계가 가장 오래된 첫째가 나간다.
        second = world.SpawnBrain();
        REQUIRE(world.StartTree(second, trees.set));
        REQUIRE(WaitForNumber(world, two, second, 2));
        CHECK(two.Timelines().Size() == 2);
        third = world.SpawnBrain();
        REQUIRE(world.StartTree(third, trees.set));
        REQUIRE(WaitForNumber(world, two, third, 2));
        CHECK(two.Timelines().Size() == 2);
        CHECK(two.Find(first) == nullptr);
        CHECK(two.Find(second) != nullptr);
        CHECK(shortest.Timelines().Size() == 3);
    }

    REQUIRE(two.Find(third) != nullptr);
    CHECK(!two.Find(third)->OwnerName().IsEmpty());
    CHECK(!two.Find(third)->Owner().IsNull());
    CHECK(two.Find(third)->Steps()[0]->trees[0].info->NodeName(1) == "Quick");
    CHECK(two.LostSteps() == 0);
    two.Clear();
    CHECK(two.Timelines().IsEmpty());
}

// 17.3절: 모두의 상한은 component 수로 나눈다. component가 늘면 앞의 기록도 새 몫으로 줄인다.
TEST(BehaviorTreeRecorder_SharedLimit) {
    LoopingScene trees;
    REQUIRE(trees.set);
    SystemAllocator allocator;
    BehaviorTreeRecorderOptions options;
    options.totalSteps = 40;
    BehaviorTreeRecorder recorder(allocator, options);
    StepWorld world(allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(recorder));
    const ObjectHandle first = world.SpawnBrain();
    REQUIRE(world.StartTree(first, trees.set));
    REQUIRE(WaitForNumber(world, recorder, first, 45));
    CHECK(StepCount(recorder, first) == 40);

    // 첫째는 더 돌지 않아도 줄어든다. 남는 것은 마지막 것들이다.
    world.StopTree(first, BtStopMode::Forced);
    const uint64 last = LastNumber(recorder, first);
    const ObjectHandle second = world.SpawnBrain();
    REQUIRE(world.StartTree(second, trees.set));
    REQUIRE(WaitForNumber(world, recorder, second, 1));
    CHECK(StepCount(recorder, first) == 20);
    CHECK(LastNumber(recorder, first) == last);
    REQUIRE(WaitForNumber(world, recorder, second, 25));
    CHECK(StepCount(recorder, second) == 20);
    CHECK(recorder.LostSteps() == 0);
}

// 17.3절: 메모리가 없으면 그 단계만 잃고 센다. 중단점은 그래도 맞는다.
TEST(BehaviorTreeRecorder_AllocationFailure) {
    LoopingScene trees;
    REQUIRE(trees.set);
    SystemAllocator system;
    NFailAllocator failing(system);
    BehaviorTreeRecorder recorder(failing);
    StepLog log;
    StepWorld world(system);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(recorder));
    REQUIRE(world.Listen(log));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, trees.set));
    REQUIRE(world.WaitForSteps(log, 1));
    REQUIRE(recorder.AddBreakpoint({log.steps[0]->trees[0].info->asset, 1}));
    recorder.Clear();
    recorder.ClearHit();
    const usize before = log.steps.Size();
    failing.FailFromAttempt(1);
    REQUIRE(world.WaitForSteps(log, before + 2));
    failing.DisableFailure();
    CHECK(recorder.LostSteps() == log.steps.Size() - before);
    CHECK(recorder.Timelines().IsEmpty());
    REQUIRE(recorder.Hit() != nullptr);
    CHECK(recorder.Hit()->component == brain);

    const uint64 number = log.steps.Last()->number;
    REQUIRE(WaitForNumber(world, recorder, brain, number + 2));
    CHECK(recorder.Find(brain)->Steps()[0]->number == number + 1);
}

// 17.3절: 중단점은 노드가 활성 경로에 들어올 때 한 번 맞는다. 쌓인 트리를 모두 보고, 맞은 뒤에는
// ClearHit까지 무시한다.
TEST(BehaviorTreeRecorder_Breakpoints) {
    SubtreeScene trees;
    REQUIRE(trees.IsReady());
    SystemAllocator allocator;
    BehaviorTreeRecorder recorder(allocator);
    uint32 calls = 0;
    recorder.onBreakpoint = Delegate<void(const BehaviorTreeBreakpointHit&)>::CreateLambda(
        [&calls](const BehaviorTreeBreakpointHit&) noexcept { ++calls; });

    // Sub의 순번은 SubRoot 0, A 1, B 2다.
    const BehaviorTreeBreakpoint atSub{trees.sub, 0};
    const BehaviorTreeBreakpoint atB{trees.sub, 2};
    REQUIRE(recorder.AddBreakpoint(atSub));
    REQUIRE(recorder.AddBreakpoint(atSub));
    CHECK(recorder.Breakpoints().Size() == 1);
    CHECK(!recorder.RemoveBreakpoint(atB));

    StepWorld world(allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(recorder));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, trees.set));

    // 하위 트리에 들어간 셋째 단계에서 맞는다. 이어지는 자식에서는 맞지 않는다.
    REQUIRE(WaitForNumber(world, recorder, brain, 3));
    REQUIRE(recorder.Hit() != nullptr);
    CHECK(recorder.Hit()->breakpoint == atSub);
    CHECK(recorder.Hit()->component == brain);
    CHECK(recorder.Hit()->step == 3);
    CHECK(recorder.Hit()->tree == 1);
    CHECK(calls == 1);
    recorder.ClearHit();
    REQUIRE(WaitForNumber(world, recorder, brain, 5));
    CHECK(recorder.Hit() == nullptr);

    // 다시 시작하면 앞 단계와 이어지지 않는다. 먼저 맞은 것이 남고 뒤의 것은 무시한다.
    REQUIRE(recorder.AddBreakpoint(atB));
    world.StopTree(brain, BtStopMode::Forced);
    REQUIRE(world.StartTree(brain, trees.set));
    REQUIRE(WaitForNumber(world, recorder, brain, 10));
    REQUIRE(recorder.Hit() != nullptr);
    CHECK(recorder.Hit()->breakpoint == atSub);
    CHECK(recorder.Hit()->step == 8);
    CHECK(calls == 2);

    // component 하나만 본다.
    recorder.ClearHit();
    CHECK(recorder.RemoveBreakpoint(atSub));
    recorder.SetBreakpointComponent(brain);
    const ObjectHandle other = world.SpawnBrain();
    REQUIRE(world.StartTree(other, trees.set));
    REQUIRE(WaitForNumber(world, recorder, other, 5));
    CHECK(recorder.Hit() == nullptr);
    recorder.SetBreakpointComponent({});
    world.StopTree(other, BtStopMode::Forced);
    REQUIRE(world.StartTree(other, trees.set));
    REQUIRE(WaitForNumber(world, recorder, other, 10));
    REQUIRE(recorder.Hit() != nullptr);
    CHECK(recorder.Hit()->breakpoint == atB);
    CHECK(recorder.Hit()->component == other);
    CHECK(recorder.Hit()->step == 9);

    recorder.ClearHit();
    recorder.ClearBreakpoints();
    CHECK(recorder.Breakpoints().IsEmpty());
}

// 17.3절: 부모 트리의 노드는 하위 트리에 들어가거나 나올 때 다시 맞지 않는다.
TEST(BehaviorTreeRecorder_ParentBreakpoints) {
    SubtreeScene trees;
    REQUIRE(trees.IsReady());
    SystemAllocator allocator;
    BehaviorTreeRecorder recorder(allocator);

    // Main의 순번은 Root 0, First 1, Run 2, Last 3이다.
    REQUIRE(recorder.AddBreakpoint({trees.main, 0}));
    REQUIRE(recorder.AddBreakpoint({trees.main, 2}));
    StepWorld world(allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(recorder));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, trees.set));

    // 1 First, 2 Run, 3 Run/A, 4 Run/B, 5 Last.
    struct Expected {
        uint64 step;
        BtExecutionIndex node;
    };

    for (const Expected& expected : {Expected{1, 0}, Expected{2, 2}}) {
        REQUIRE(WaitForNumber(world, recorder, brain, expected.step));
        REQUIRE(recorder.Hit() != nullptr);
        CHECK(recorder.Hit()->step == expected.step);
        CHECK(recorder.Hit()->tree == 0);
        const BehaviorTreeBreakpoint breakpoint{trees.main, expected.node};
        CHECK(recorder.Hit()->breakpoint == breakpoint);
        recorder.ClearHit();
    }

    REQUIRE(WaitForNumber(world, recorder, brain, 5));
    CHECK(recorder.Hit() == nullptr);
}

// 17.4절: 단계를 앞뒤로 옮긴다. 건너뛰기는 보이는 트리의 하위 트리를 지나치고, 나가기는 그 트리를
// 떠난 첫 단계로 간다.
TEST(BehaviorTreeDebugger_Steps) {
    SubtreeScene trees;
    REQUIRE(trees.IsReady());
    SystemAllocator allocator;
    BehaviorTreeRecorder recorder(allocator);
    BehaviorTreeRecorderOptions few;
    few.stepsPerComponent = 2;
    BehaviorTreeRecorder shortest(allocator, few);
    BehaviorTreeDebugger view(recorder);
    BehaviorTreeDebugger dropped(shortest);
    CHECK(view.Timeline() == nullptr);
    CHECK(view.Step() == nullptr);
    CHECK(view.Tree() == nullptr);
    CHECK(!view.StepBackInto());
    CHECK(!view.StepForwardOver());

    StepWorld world(allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(recorder));
    REQUIRE(world.Listen(shortest));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, trees.set));
    view.SelectComponent(brain);
    dropped.SelectComponent(brain);
    REQUIRE(WaitForNumber(world, recorder, brain, 1));
    REQUIRE(dropped.SelectStep(1));

    // 1 First, 2 Run, 3 Run/A, 4 Run/B, 5 Last. 마지막 단계의 가장 안쪽 트리를 따라간다.
    REQUIRE(WaitForNumber(world, recorder, brain, 3));
    CHECK(view.IsFollowingLatest());
    CHECK(Shows(view, 3, 1));
    REQUIRE(WaitForNumber(world, recorder, brain, 5));
    CHECK(Shows(view, 5, 0));
    CHECK(view.IsLatest());
    CHECK(!view.CanStepForwardInto());
    CHECK(!view.CanStepForwardOver());
    CHECK(!view.CanStepOut());
    CHECK(!view.StepForwardInto());

    // 고른 단계가 버려졌다.
    CHECK(dropped.Step() == nullptr);
    CHECK(dropped.Tree() == nullptr);
    CHECK(!dropped.IsLatest());
    CHECK(!dropped.CanStepBackInto());
    CHECK(!dropped.CanStepForwardOver());
    CHECK(!dropped.StepOut());
    dropped.FollowLatest();
    CHECK(Shows(dropped, 5, 0));

    // Last에서 뒤로 건너뛰면 하위 트리를 지나 Run이다.
    CHECK(view.StepBackOver());
    CHECK(Shows(view, 2, 0));
    CHECK(!view.IsFollowingLatest());
    CHECK(!view.IsLatest());
    CHECK(view.StepForwardOver());
    CHECK(Shows(view, 5, 0));

    // 하나씩 가면 하위 트리에 들어간다. 그 안에서는 그 안의 단계로 건너뛴다.
    CHECK(view.StepBackInto());
    CHECK(Shows(view, 4, 1));
    CHECK(view.StepBackOver());
    CHECK(Shows(view, 3, 1));
    CHECK(view.StepForwardInto());
    CHECK(Shows(view, 4, 1));
    CHECK(view.StepBackInto());
    CHECK(view.StepOut());
    CHECK(Shows(view, 5, 0));

    // 부모 트리를 보고 있으면 하위 트리의 남은 단계를 지나친다.
    CHECK(view.SelectStep(3));
    CHECK(view.SelectTree(0));
    CHECK(Shows(view, 3, 0));
    CHECK(!view.SelectTree(2));
    CHECK(!view.CanStepOut());
    CHECK(view.StepForwardOver());
    CHECK(Shows(view, 5, 0));

    // 떠난 하위 트리도 고를 수 있다. 이미 떠났으므로 나갈 데가 없다.
    CHECK(view.SelectTree(1));
    CHECK(view.Tree()->hasLeft);
    CHECK(!view.CanStepOut());

    // 처음이다.
    CHECK(view.SelectStep(1));
    CHECK(!view.CanStepBackInto());
    CHECK(!view.CanStepBackOver());
    CHECK(!view.StepBackOver());
    CHECK(Shows(view, 1, 0));
    CHECK(!view.SelectStep(99));
    CHECK(Shows(view, 1, 0));

    const double seconds = recorder.Find(brain)->Steps()[3]->worldTime;
    CHECK(view.SelectTime(seconds));
    CHECK(Shows(view, 4, 1));
    CHECK(!view.SelectTime(-1.0));
    CHECK(Shows(view, 4, 1));

    view.SelectComponent({});
    CHECK(view.Timeline() == nullptr);
    CHECK(view.TreeIndex() == 0);
}

// 17.4절: 노드를 그리는 상태다. 순번의 범위로 물으면 그 안의 노드를 하나로 본다.
TEST(BehaviorTreeDebugger_NodeState) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent, D Both, E), P(parallel) [M(latent), W(latent)]]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle parallel = scene.Node<BtSimpleParallel>(tree, "P");
    const ObjectHandle a = MakeTask(scene, tree, "A");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, a));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, tree, "D", BtFlowAbortMode::Both)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, tree, "E")));
    REQUIRE(scene.AddChild(root, parallel));
    REQUIRE(scene.AddChild(parallel, MakeTask(scene, tree, "M")));
    REQUIRE(scene.AddChild(parallel, MakeTask(scene, tree, "W")));
    for (const char* const name : {"A", "M", "W"}) {
        scene.control.For(name).result = BtNodeResult::InProgress;
    }

    scene.control.For("E").condition = false;
    auto built = scene.Build(tree);
    REQUIRE(built);

    SystemAllocator allocator;
    BehaviorTreeRecorder recorder(allocator);
    BehaviorTreeDebugger view(recorder);
    StepWorld world(allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(recorder));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    view.SelectComponent(brain);
    CHECK(!view.NodeState(0).IsActive());
    CHECK(view.NodeValue(0).IsEmpty());
    REQUIRE(WaitForNumber(world, recorder, brain, 2));
    REQUIRE(view.SelectStep(1));

    // "Root>P>M +D | Root! E- A-"
    const BehaviorTreeStepTree& shown = *view.Tree();
    const auto node = [&](StringView name) noexcept { return StepNode(shown, name); };
    const auto state = [&](StringView name) noexcept { return view.NodeState(node(name)); };
    CHECK(state("Root").isOnActivePath);
    CHECK(state("Root").isTrigger);
    CHECK(!state("Root").wasSearched);
    CHECK(state("M").isOnActivePath);
    CHECK(!state("M").isActiveAuxiliary);
    CHECK(!state("W").IsActive());
    CHECK(!state("D").isOnActivePath);
    CHECK(state("D").isActiveAuxiliary);
    CHECK(!state("D").wasSearched);
    CHECK(!state("E").IsActive());
    CHECK(state("E").wasSearched);
    CHECK(!state("E").hasPassed);
    CHECK(state("E").searchIndex == 0);
    CHECK(state("A").wasSearched);
    CHECK(state("A").searchIndex == 1);
    CHECK(view.NodeValue(node("P")) == "main task: not active");
    CHECK(view.NodeValue(node("M")).IsEmpty());

    // D와 E를 묶은 칸이다.
    const BehaviorTreeNodeState both = view.NodeState(node("D"), node("E"));
    CHECK(both.isActiveAuxiliary);
    CHECK(both.wasSearched);
    CHECK(!both.hasPassed);

    // "Root>P>W +D +M | M+"
    view.FollowLatest();
    CHECK(state("M").isActiveAuxiliary);
    CHECK(!state("M").isTrigger);
    CHECK(state("M").hasPassed);
    CHECK(view.NodeValue(node("P")) == "main task: active");

    // E가 막고 있어 D의 요청은 버린다.
    CHECK(world.FlowAbort(brain, "D"));
    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept { value.PauseLogic("test"); }));
    REQUIRE(WaitForNumber(world, recorder, brain, 3));
    CHECK(state("D").isDiscardedTrigger);
    CHECK(!state("D").isTrigger);
}

} // namespace ai_behavior_tree_recorder_tests_file

} // namespace rocks::test::ai_bt_run
#endif
