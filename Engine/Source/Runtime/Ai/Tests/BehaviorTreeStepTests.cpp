#include "../Private/BehaviorTree/Debugger/BehaviorTreeStepWriter.h"
#include "BehaviorTreeStepTestSupport.h"

#include <Ai/BehaviorTree/Debugger/BehaviorTreeNodeValue.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.h>
#include <Base/InitializerList.h>
#include <Core/Time/GameClock.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>
#include <TestSupport/NFailAllocator.h>

// behavior tree가 남기는 단계의 시험이다(Docs/Design/AiRuntime 17장).
#if !ROCKS_BUILD_RELEASE
namespace rocks::test::ai_bt_run {

namespace ai_behavior_tree_step_tests_file {

namespace {

ROCKS_DEFINE_TAG(AiStepTestSwapTag, "AiStepTest.Swap");

constexpr const char* LostStepTemplate =
    "A behavior tree debug step could not be recorded: {Error}";

// brain의 blackboard를 set의 뿌리 트리 것으로 시작하고 돌려준다.
ObjectHandle StartBlackboard(BtWorld& world, ObjectHandle brain, const TreeSet& set) noexcept {
    auto actor =
        world.On(brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
    if (!actor) {
        return {};
    }

    const ObjectHandle blackboard =
        world.Current().FindComponent<BlackboardComponent>(actor.Value());
    const auto started = world.Current().With<BlackboardComponent>(
        blackboard, [&](BlackboardComponent& value) noexcept {
            return value.InitializeBlackboard(set->Template(0)->Blackboard());
        });
    return started ? blackboard : ObjectHandle{};
}

} // namespace

// 17.1절: task를 실행할 때마다 한 단계다. 활성 경로와 활성 decorator, service, 병렬 task가 있고
// 번호가 이어진다.
TEST(BehaviorTreeSteps_ActivePath) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(sequence, S) [A(SA), B(latent, D Self)]
    const ObjectHandle plainTree = scene.Tree(1);
    const ObjectHandle plainRoot = scene.Node<BtSequence>(plainTree, "Root");
    const ObjectHandle a = MakeTask(scene, plainTree, "A");
    const ObjectHandle b = MakeTask(scene, plainTree, "B");
    REQUIRE(scene.SetRoot(plainTree, plainRoot));
    REQUIRE(scene.AddService<BtCompositeNode>(plainRoot,
                                              MakeService(scene, plainTree, "S", 10.0f, 0.0f)));
    REQUIRE(scene.AddChild(plainRoot, a));
    REQUIRE(scene.AddChild(plainRoot, b));
    REQUIRE(scene.AddService<BtTaskNode>(a, MakeService(scene, plainTree, "SA", 10.0f, 0.0f)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        b, MakeDecorator(scene, plainTree, "D", BtFlowAbortMode::Self)));
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto plain = scene.Build(plainTree);
    REQUIRE(plain);

    // Root(selector) [P(parallel) [M(latent), W(latent)]]
    const ObjectHandle parallelTree = scene.Tree(2);
    const ObjectHandle parallelRoot = scene.Node<BtSelector>(parallelTree, "Root");
    const ObjectHandle parallel = scene.Node<BtSimpleParallel>(parallelTree, "P");
    REQUIRE(scene.SetRoot(parallelTree, parallelRoot));
    REQUIRE(scene.AddChild(parallelRoot, parallel));
    REQUIRE(scene.AddChild(parallel, MakeTask(scene, parallelTree, "M")));
    REQUIRE(scene.AddChild(parallel, MakeTask(scene, parallelTree, "W")));
    scene.control.For("M").result = BtNodeResult::InProgress;
    scene.control.For("W").result = BtNodeResult::InProgress;
    auto background = scene.Build(parallelTree);
    REQUIRE(background);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle first = world.SpawnBrain();
    REQUIRE(world.StartTree(first, plain.Value()));
    REQUIRE(world.WaitForSteps(log, 2));
    ExpectStep(log, 0, "Root>A +S +SA | Root!", __LINE__);
    ExpectStep(log, 1, "Root>B +S +D | A+", __LINE__);
    CHECK(log.steps[0]->number == 1);
    CHECK(log.steps[1]->number == 2);
    CHECK(log.steps[0]->run == 1);
    CHECK(log.steps[1]->run == 1);
    CHECK(!log.steps[0]->isPaused);
    CHECK(log.steps[0]->worldTime < log.steps[1]->worldTime);
    CHECK(log.steps[1]->worldTime == world.Current().Clock().GameTimeSeconds());

    // 멈춰 있는 동안에는 단계가 없다.
    world.Frames(3);
    CHECK(log.steps.Size() == 2);

    log.steps.Clear();
    const ObjectHandle second = world.SpawnBrain();
    REQUIRE(world.StartTree(second, background.Value()));
    REQUIRE(world.WaitForSteps(log, 2));
    ExpectStep(log, 0, "Root>P>M | Root!", __LINE__);
    ExpectStep(log, 1, "Root>P>W +M | M+", __LINE__);
    // 번호는 component마다 센다.
    CHECK(log.steps[0]->number == 1);
}

// 17.1절: 앞 단계에서 여기까지 거친 노드다. 막은 decorator, 실패한 노드, 받은 요청과 버린 요청이
// 있고, 활성 경로에 든 노드의 결과는 없다.
TEST(BehaviorTreeSteps_Flow) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent, D Both), C(실패), X(selector) [Y(실패)], B(latent)]
    const ObjectHandle searchTree = scene.Tree(1);
    const ObjectHandle searchRoot = scene.Node<BtSelector>(searchTree, "Root");
    const ObjectHandle a = MakeTask(scene, searchTree, "A");
    const ObjectHandle x = scene.Node<BtSelector>(searchTree, "X");
    REQUIRE(scene.SetRoot(searchTree, searchRoot));
    REQUIRE(scene.AddChild(searchRoot, a));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        a, MakeDecorator(scene, searchTree, "D", BtFlowAbortMode::Both)));
    REQUIRE(scene.AddChild(searchRoot, MakeTask(scene, searchTree, "C")));
    REQUIRE(scene.AddChild(searchRoot, x));
    REQUIRE(scene.AddChild(x, MakeTask(scene, searchTree, "Y")));
    REQUIRE(scene.AddChild(searchRoot, MakeTask(scene, searchTree, "B")));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    scene.control.For("C").result = BtNodeResult::Failed;
    scene.control.For("Y").result = BtNodeResult::Failed;
    scene.control.For("D").condition = false;
    auto search = scene.Build(searchTree);
    REQUIRE(search);

    // Root(selector) [A2(latent, D2 Both, E), B2(latent)]
    const ObjectHandle requestTree = scene.Tree(2);
    const ObjectHandle requestRoot = scene.Node<BtSelector>(requestTree, "Root");
    const ObjectHandle a2 = MakeTask(scene, requestTree, "A2");
    REQUIRE(scene.SetRoot(requestTree, requestRoot));
    REQUIRE(scene.AddChild(requestRoot, a2));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        a2, MakeDecorator(scene, requestTree, "D2", BtFlowAbortMode::Both)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(a2, MakeDecorator(scene, requestTree, "E")));
    REQUIRE(scene.AddChild(requestRoot, MakeTask(scene, requestTree, "B2")));
    scene.control.For("A2").result = BtNodeResult::InProgress;
    scene.control.For("B2").result = BtNodeResult::InProgress;
    scene.control.For("E").condition = false;
    auto request = scene.Build(requestTree);
    REQUIRE(request);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle searching = world.SpawnBrain();
    REQUIRE(world.StartTree(searching, search.Value()));
    REQUIRE(world.WaitForSteps(log, 3));
    ExpectStep(log, 0, "Root>C +D | Root! D- A-", __LINE__);
    ExpectStep(log, 1, "Root>X>Y +D | C-", __LINE__);
    ExpectStep(log, 2, "Root>B +D | Y- X-", __LINE__);

    // 앞 가지로 들어간다. 중단한 B는 결과가 없다.
    scene.control.For("D").condition = true;
    CHECK(world.FlowAbort(searching, "D"));
    REQUIRE(world.WaitForSteps(log, 4));
    ExpectStep(log, 3, "Root>A +D | D!", __LINE__);

    // 그 가지를 떠난다.
    scene.control.For("D").condition = false;
    CHECK(world.FlowAbort(searching, "D"));
    REQUIRE(world.WaitForSteps(log, 5));
    ExpectStep(log, 4, "Root>C +D | D! A-", __LINE__);
    world.StopTree(searching, BtStopMode::Forced);

    // 다른 decorator가 막아 버린 요청은 다음 단계에 남는다.
    log.steps.Clear();
    const ObjectHandle requesting = world.SpawnBrain();
    REQUIRE(world.StartTree(requesting, request.Value()));
    REQUIRE(world.WaitForSteps(log, 1));
    ExpectStep(log, 0, "Root>B2 +D2 | Root! E- A2-", __LINE__);
    CHECK(world.FlowAbort(requesting, "D2"));
    world.Frames(2);
    CHECK(log.steps.Size() == 1);
    scene.control.For("E").condition = true;
    CHECK(world.FlowAbort(requesting, "D2"));
    REQUIRE(world.WaitForSteps(log, 2));
    ExpectStep(log, 1, "Root>A2 +D2 | D2? D2! E-", __LINE__);
}

// 17.1절: 논리 연산으로 묶은 decorator는 맨 바깥 연산에서 막은 묶음의 첫 decorator를 적는다.
TEST(BehaviorTreeSteps_LogicOperations) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(A1 && (A2 || A3)), C(C1 && !C2), E(E1 || E2), B(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle a = MakeTask(scene, tree, "A");
    const ObjectHandle c = MakeTask(scene, tree, "C");
    const ObjectHandle e = MakeTask(scene, tree, "E");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, a));
    REQUIRE(scene.AddChild(root, c));
    REQUIRE(scene.AddChild(root, e));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    for (const char* const name : {"A1", "A2", "A3"}) {
        REQUIRE(scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, tree, name)));
    }

    for (const char* const name : {"C1", "C2"}) {
        REQUIRE(scene.AddDecorator<BtTaskNode>(c, MakeDecorator(scene, tree, name)));
    }

    for (const char* const name : {"E1", "E2"}) {
        REQUIRE(scene.AddDecorator<BtTaskNode>(e, MakeDecorator(scene, tree, name)));
    }

    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::And, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Or, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Test, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Test, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(c, BtDecoratorLogicOp::And, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(c, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.AddOp<BtTaskNode>(c, BtDecoratorLogicOp::Not, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(c, BtDecoratorLogicOp::Test, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(e, BtDecoratorLogicOp::Or, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(e, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.AddOp<BtTaskNode>(e, BtDecoratorLogicOp::Test, 1));
    for (const char* const name : {"A2", "A3", "E1", "E2"}) {
        scene.control.For(name).condition = false;
    }

    scene.control.For("B").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    REQUIRE(world.StartTree(world.SpawnBrain(), built.Value()));
    REQUIRE(world.WaitForSteps(log, 1));
    ExpectStep(log, 0, "Root>B | Root! A2- A- C2- C- E1- E-", __LINE__);
}

// 17.1절: 노드의 값은 task를 실행한 뒤의 것이고 blackboard는 탐색을 시작할 때의 것이다.
TEST(BehaviorTreeSteps_Values) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(sequence) [First, P(parallel) [W(기다리기 2.5초), L(latent)]]
    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, "Count", BlackboardKeyKind::Int));
    REQUIRE(scene.AddKey(board, "Alert", BlackboardKeyKind::Bool));
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    const ObjectHandle parallel = scene.Node<BtSimpleParallel>(tree, "P");
    const ObjectHandle wait = scene.Node<BtTaskWait>(tree, "W");
    scene.Get<BtTaskWait>(wait)->waitTime.defaultValue = 2.5f;
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "First")));
    REQUIRE(scene.AddChild(root, parallel));
    REQUIRE(scene.AddChild(parallel, wait));
    REQUIRE(scene.AddChild(parallel, MakeTask(scene, tree, "L")));
    scene.control.For("L").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle brain = world.SpawnBrain(true);
    const ObjectHandle blackboard = StartBlackboard(world, brain, built.Value());
    REQUIRE(!blackboard.IsNull());
    const auto setCount = [&](int32 count) noexcept {
        return world.Current()
            .With<BlackboardComponent>(blackboard,
                                       [&](BlackboardComponent& value) noexcept {
                                           return value.SetValueAsInt(value.KeyIdByText("Count"),
                                                                      count);
                                       })
            .IsOk();
    };
    REQUIRE(setCount(3));
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 1));

    // First가 끝난 뒤, 다음 탐색 전에 바꾼다.
    REQUIRE(setCount(4));
    REQUIRE(world.WaitForSteps(log, 3));
    ExpectStep(log, 1, "Root>P>W | First+", __LINE__);
    ExpectStep(log, 2, "Root>P>L +W | W+", __LINE__);

    const char* const counts[] = {"3", "4", "4"};
    for (usize index = 0; index < 3; ++index) {
        const BehaviorTreeStepBlackboard* const keys = log.steps[index]->blackboard.Get();
        REQUIRE(keys != nullptr);
        REQUIRE(keys->keys.Size() == 2);
        bool hasCount = false;
        bool hasAlert = false;
        for (const BehaviorTreeStepKey& key : keys->keys) {
            hasCount = hasCount || (key.name.View() == "Count" && key.text.View() == counts[index]);
            hasAlert = hasAlert || (key.name.View() == "Alert" && key.text.View() == "false");
        }

        CHECK(hasCount);
        CHECK(hasAlert);
    }

    // W의 값은 실행한 뒤의 것이다. 기다리는 시간에는 이번 Tick의 시간이 더해져 있다. P는 실행 전에
    // 읽으므로 아직 활성이 아니다.
    const BehaviorTreeStepTree& waiting = log.steps[1]->trees[0];
    CHECK(StepValue(waiting, "W").StartsWith("remaining: 2.5"));
    CHECK(StepValue(waiting, "P") == "main task: not active");
    CHECK(StepValue(waiting, "L").IsEmpty());
    CHECK(waiting.values.Size() == 2);
    CHECK(StepValue(log.steps[2]->trees[0], "P") == "main task: active");

    // component에서 바로 읽은 값도 같은 모양이다.
    SystemAllocator allocator;
    Array<BehaviorTreeNodeValue> values(allocator);
    Array<BehaviorTreeNodeValue> outside(allocator);
    CHECK(world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        CHECK(value.DescribeNodeValues(0, values).IsOk());
        CHECK(value.DescribeNodeValues(1, outside).IsOk());
    }));
    REQUIRE(values.Size() == 2);
    CHECK(values[0].node == StepNode(waiting, "P"));
    CHECK(values[0].text.View() == "main task: active");
    CHECK(values[1].node == StepNode(waiting, "W"));
    CHECK(outside.IsEmpty());
}

// 17.1절: 하위 트리는 뿌리 트리 뒤에 쌓이고, 떠난 단계에만 hasLeft로 붙는다. 트리의 정보는 같은
// 트리의 단계끼리 나눈다.
TEST(BehaviorTreeSteps_Subtrees) {
    SubtreeScene trees;
    REQUIRE(trees.IsReady());
    StepLog log;
    {
        StepWorld world(log.allocator);
        REQUIRE(world.Start());
        REQUIRE(world.Listen(log));
        REQUIRE(world.StartTree(world.SpawnBrain(), trees.set));
        REQUIRE(world.WaitForSteps(log, 5));
        ExpectStep(log, 0, "Root>First | Root!", __LINE__);
        ExpectStep(log, 1, "Root>Run | First+", __LINE__);
        ExpectStep(log, 2, "Root>Run / SubRoot>A | SubRoot!", __LINE__);
        ExpectStep(log, 3, "Root>Run / SubRoot>B | A+", __LINE__);
        ExpectStep(log, 4, "Root>Last | Run+ / left (SubRoot) | B+ SubRoot+", __LINE__);
    }

    // World가 끝난 뒤에도 읽는다.
    CHECK(log.steps[3]->StackSize() == 2);
    CHECK(log.steps[4]->StackSize() == 1);
    const BehaviorTreeStepTree& main = log.steps[3]->trees[0];
    const BehaviorTreeStepTree& sub = log.steps[3]->trees[1];
    CHECK(main.info->asset == trees.main);
    CHECK(sub.info->asset == trees.sub);
    CHECK(main.info.Get() == log.steps[0]->trees[0].info.Get());
    CHECK(sub.info.Get() == log.steps[4]->trees[1].info.Get());
    REQUIRE(sub.info->nodes.Size() == 3);
    CHECK(sub.info->nodes[0].kind == BtRuntimeNodeKind::Composite);
    CHECK(sub.info->nodes[0].parent == InvalidBtExecutionIndex);
    CHECK(sub.info->nodes[1].kind == BtRuntimeNodeKind::Task);
    CHECK(sub.info->nodes[1].parent == 0);
    CHECK(sub.info->NodeName(3).IsEmpty());
}

// 17.1절: 세 겹으로 쌓인 하위 트리다. 안쪽부터 끝나면 떠난 트리가 뿌리 쪽부터 붙는다. 뿌리 트리의
// decorator가 중단해서 버린 하위 트리는 붙지 않는다.
TEST(BehaviorTreeSteps_NestedSubtrees) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Run1(→ Mid, D Self), Last(latent)]
    // Mid: MidRoot(sequence) [Run2(→ Leaf)]
    // Leaf: LeafRoot(sequence) [A(latent)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle mid = scene.Tree(2);
    const ObjectHandle leaf = scene.Tree(3);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle outerRun = scene.Node<BtTaskRunBehavior>(main, "Run1");
    const ObjectHandle midRoot = scene.Node<BtSequence>(mid, "MidRoot");
    const ObjectHandle innerRun = scene.Node<BtTaskRunBehavior>(mid, "Run2");
    const ObjectHandle leafRoot = scene.Node<BtSequence>(leaf, "LeafRoot");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, outerRun));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "Last")));
    REQUIRE(scene.AddDecorator<BtTaskNode>(outerRun,
                                           MakeDecorator(scene, main, "D", BtFlowAbortMode::Self)));
    REQUIRE(scene.SetSubtree(outerRun, mid));
    REQUIRE(scene.SetRoot(mid, midRoot));
    REQUIRE(scene.AddChild(midRoot, innerRun));
    REQUIRE(scene.SetSubtree(innerRun, leaf));
    REQUIRE(scene.SetRoot(leaf, leafRoot));
    REQUIRE(scene.AddChild(leafRoot, MakeTask(scene, leaf, "A", ai_fixture::TestNotifyTick)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("A").tickResult = BtNodeResult::Failed;
    scene.control.For("Last").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle failing = world.SpawnBrain();
    REQUIRE(world.StartTree(failing, built.Value()));
    REQUIRE(world.WaitForSteps(log, 3));
    ExpectStep(log, 2, "Root>Run1 +D / MidRoot>Run2 / LeafRoot>A | LeafRoot!", __LINE__);
    CHECK(log.steps[2]->StackSize() == 3);
    scene.control.For("A").finishOnTick = true;
    REQUIRE(world.WaitForSteps(log, 4));
    scene.control.For("A").finishOnTick = false;
    ExpectStep(log, 3,
               "Root>Last | Run1- / left (MidRoot) | Run2- MidRoot- / left (LeafRoot) | A- "
               "LeafRoot-",
               __LINE__);
    CHECK(log.steps[3]->StackSize() == 1);

    log.steps.Clear();
    const ObjectHandle aborted = world.SpawnBrain();
    REQUIRE(world.StartTree(aborted, built.Value()));
    REQUIRE(world.WaitForSteps(log, 3));
    scene.control.For("D").condition = false;
    CHECK(world.FlowAbort(aborted, "D"));
    REQUIRE(world.WaitForSteps(log, 4));
    ExpectStep(log, 3, "Root>Last | D! Run1-", __LINE__);
}

// 17.1절: 논리를 멈추면 한 단계가 생기고, 고를 노드가 없으면 활성 노드가 없는 단계가 생긴다.
// 트리를 다시 시작하면 run이 늘고 번호는 이어진다.
TEST(BehaviorTreeSteps_PauseAndFinish) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "A", ai_fixture::TestNotifyTick)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 1));
    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept { value.PauseLogic("test"); }));
    REQUIRE(log.steps.Size() == 2);
    ExpectStep(log, 1, "Root>A", __LINE__);
    CHECK(log.steps[1]->isPaused);
    CHECK(world.On(brain,
                   [](BehaviorTreeComponent& value) noexcept { (void)value.ResumeLogic("test"); }));

    // 끝난 단계 뒤에 처음부터 다시 돈다.
    scene.control.For("A").finishOnTick = true;
    REQUIRE(world.WaitForSteps(log, 3));
    scene.control.For("A").finishOnTick = false;
    ExpectStep(log, 2, "(Root) | A+ Root+", __LINE__);
    CHECK(!log.steps[2]->isPaused);
    REQUIRE(world.WaitForSteps(log, 4));
    ExpectStep(log, 3, "Root>A | Root!", __LINE__);
    CHECK(log.steps[3]->run == 1);

    // blackboard가 없는 component다.
    CHECK(!log.steps[3]->blackboard);

    world.StopTree(brain, BtStopMode::Forced);
    CHECK(log.steps.Size() == 4);
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 5));
    ExpectStep(log, 4, "Root>A | Root!", __LINE__);
    CHECK(log.steps[4]->run == 2);
    CHECK(log.steps[4]->number == 5);
}

// 17.1절: task가 실행 중에 논리를 멈추면 그 task의 단계가 먼저 나간다. 실행 중에 트리를 멈춰도 그
// task의 단계는 있다.
TEST(BehaviorTreeSteps_LogicChangedInExecute) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const char* const names[] = {"P", "S"};
    TreeSet sets[2];
    for (usize index = 0; index < 2; ++index) {
        const ObjectHandle tree = scene.Tree(index + 1);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.AddChild(root, MakeTask(scene, tree, names[index])));
        scene.control.For(names[index]).result = BtNodeResult::InProgress;
        auto built = scene.Build(tree);
        REQUIRE(built);
        sets[index] = Move(built.Value());
    }

    scene.control.For("P").pauseOnExecute = true;
    scene.control.For("S").stopOnExecute = true;

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    REQUIRE(world.StartTree(world.SpawnBrain(), sets[0]));
    REQUIRE(world.WaitForSteps(log, 1));
    REQUIRE(log.steps.Size() == 2);
    ExpectStep(log, 0, "Root>P | Root!", __LINE__);
    CHECK(!log.steps[0]->isPaused);
    ExpectStep(log, 1, "Root>P", __LINE__);
    CHECK(log.steps[1]->isPaused);
    CHECK(log.steps[1]->number == 2);

    log.steps.Clear();
    const ObjectHandle stopper = world.SpawnBrain();
    REQUIRE(world.StartTree(stopper, sets[1]));
    REQUIRE(world.WaitForSteps(log, 1));
    CHECK(!world.Started(stopper));
    world.Frames(2);
    CHECK(log.steps.Size() == 1);
    ExpectStep(log, 0, "Root>S | Root!", __LINE__);
}

// 17.1절: task가 실행 중에 스스로 끝나면 결과는 다음 단계에 있다. 실행 중에 다른 트리를 시작해도 그
// task의 단계가 먼저 나가고, 새 트리는 새 run이다.
TEST(BehaviorTreeSteps_FinishAndReplaceInExecute) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [A(스스로 실패), B(다른 트리를 시작)] / Next: Other(sequence)
    // [X(latent)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle next = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle other = scene.Node<BtSequence>(next, "Other");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "A")));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "B")));
    REQUIRE(scene.SetRoot(next, other));
    REQUIRE(scene.AddChild(other, MakeTask(scene, next, "X")));
    for (const char* const name : {"A", "B", "X"}) {
        scene.control.For(name).result = BtNodeResult::InProgress;
    }

    auto built = scene.Build(main);
    REQUIRE(built);
    auto builtNext = scene.Build(next);
    REQUIRE(builtNext);
    TreeSet replacement = Move(builtNext.Value());

    scene.control.For("A").onExecute = [](const BtRuntimeTask& task, BehaviorTreeComponent& owner,
                                          void*) noexcept {
        task.FinishLatentTask(owner, BtNodeResult::Failed);
    };
    scene.control.For("B").onExecute = [](const BtRuntimeTask&, BehaviorTreeComponent& owner,
                                          void* context) noexcept {
        CHECK(owner.StartTree(*static_cast<const TreeSet*>(context), BtExecutionMode::Looped));
    };
    scene.control.For("B").executeContext = &replacement;

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    REQUIRE(world.StartTree(world.SpawnBrain(), built.Value()));
    REQUIRE(world.WaitForSteps(log, 3));
    ExpectStep(log, 0, "Root>A | Root!", __LINE__);
    ExpectStep(log, 1, "Root>B | A-", __LINE__);
    ExpectStep(log, 2, "Other>X | Other!", __LINE__);
    CHECK(log.steps[1]->run == 1);
    CHECK(log.steps[2]->run == 2);
    CHECK(log.steps[2]->number == 3);
    CHECK(log.steps[2]->trees[0].info->asset == next);
    world.Frames(3);
    CHECK(log.steps.Size() == 3);
}

// 17.2절: task의 단계는 실행이 끝날 때 듣고 있는 쪽이 받는다. 실행 중에 듣기 시작하면 그 단계부터
// 받고, 그만두면 받지 않는다. 듣는 이가 없어져도 트리는 그대로 돈다.
TEST(BehaviorTreeSteps_ObserversChangedInExecute) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(sequence) [A, B(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "A")));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    struct Change {
        StepWorld* world = nullptr;
        BehaviorTreeStepObserver* added = nullptr;
        BehaviorTreeStepObserver* removed = nullptr;
    };

    StepLog first;
    StepLog second;
    StepWorld world(first.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(first));
    Change change{&world, &second, &first};
    scene.control.For("A").executeContext = &change;
    scene.control.For("A").onExecute = [](const BtRuntimeTask&, BehaviorTreeComponent&,
                                          void* context) noexcept {
        const Change& wanted = *static_cast<const Change*>(context);
        if (wanted.added != nullptr) {
            CHECK(wanted.world->Listen(*wanted.added));
        }

        wanted.world->StopListening(*wanted.removed);
    };

    REQUIRE(world.StartTree(world.SpawnBrain(), built.Value()));
    REQUIRE(world.WaitForSteps(second, 2));
    CHECK(first.steps.IsEmpty());
    ExpectStep(second, 0, "Root>A | Root!", __LINE__);
    ExpectStep(second, 1, "Root>B | A+", __LINE__);

    // 듣는 이가 아무도 남지 않는다.
    change = Change{&world, nullptr, &second};
    scene.events.Clear();
    REQUIRE(world.StartTree(world.SpawnBrain(), built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("B", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(first.steps.IsEmpty());
    CHECK(second.steps.Size() == 2);
}

// 17.2절: 실행 중에 자기 component의 파괴를 청해도 정리는 뒤에 하므로 그 task의 단계는 온전히
// 나간다.
TEST(BehaviorTreeSteps_DestroyedInExecute) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "A")));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    scene.control.For("A").onExecute = [](const BtRuntimeTask&, BehaviorTreeComponent& owner,
                                          void*) noexcept {
        CHECK(owner.GetWorld().DestroyComponent(owner.Handle()));
    };
    auto built = scene.Build(tree);
    REQUIRE(built);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 1));
    world.Frames(3);
    CHECK(log.steps.Size() == 1);
    ExpectStep(log, 0, "Root>A | Root!", __LINE__);
    CHECK(!world.On(brain, [](BehaviorTreeComponent&) noexcept {}));
    CHECK(scene.events.CountOf("B", ai_fixture::TestEventKind::Execute) == 0);
}

// 17.1절: 도는 동적 하위 트리를 바꾸면 그 task가 요청으로 남고 새 트리의 정보가 온다. 정리한 뒤
// 다시 시작하면 처음 트리로 돌아간다.
TEST(BehaviorTreeSteps_DynamicSubtree) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    const tags::TagDictionary* const dictionary = world.Current().Tags();
    REQUIRE(dictionary != nullptr);
    const tags::TagId swap = dictionary->Find("AiStepTest.Swap");
    REQUIRE(swap.IsValid());

    // Main: Root(selector) [Dyn(기본 SubA)] / SubA: RootA [A(latent)] / SubB: RootB [B(latent)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle subA = scene.Tree(2);
    const ObjectHandle subB = scene.Tree(3);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle dynamic = scene.Node<BtTaskRunBehaviorDynamic>(main, "Dyn");
    const ObjectHandle rootA = scene.Node<BtSequence>(subA, "RootA");
    const ObjectHandle rootB = scene.Node<BtSequence>(subB, "RootB");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, dynamic));
    REQUIRE(scene.SetDefaultSubtree(dynamic, subA));
    scene.Get<BtTaskRunBehaviorDynamic>(dynamic)->injectionTag.id = dictionary->IdOf(swap);
    REQUIRE(scene.SetRoot(subA, rootA));
    REQUIRE(scene.AddChild(rootA, MakeTask(scene, subA, "A")));
    REQUIRE(scene.SetRoot(subB, rootB));
    REQUIRE(scene.AddChild(rootB, MakeTask(scene, subB, "B")));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);
    auto builtB = scene.Build(subB);
    REQUIRE(builtB);

    REQUIRE(world.Listen(log));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 2));
    ExpectStep(log, 0, "Root>Dyn | Root!", __LINE__);
    ExpectStep(log, 1, "Root>Dyn / RootA>A | RootA!", __LINE__);
    CHECK(log.steps[1]->trees[1].info->asset == subA);

    const auto changed = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        const auto set = value.SetDynamicSubtree(swap, builtB.Value());
        return set && set.Value();
    });
    REQUIRE(changed);
    CHECK(changed.Value());
    REQUIRE(world.WaitForSteps(log, 4));
    ExpectStep(log, 2, "Root>Dyn | Dyn!", __LINE__);
    ExpectStep(log, 3, "Root>Dyn / RootB>B | RootB!", __LINE__);
    CHECK(log.steps[3]->trees[1].info->asset == subB);
    CHECK(log.steps[3]->trees[0].info.Get() == log.steps[0]->trees[0].info.Get());
    CHECK(log.steps[3]->run == 1);

    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept { value.Cleanup(); }));
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 6));
    ExpectStep(log, 4, "Root>Dyn | Root!", __LINE__);
    ExpectStep(log, 5, "Root>Dyn / RootA>A | RootA!", __LINE__);
    CHECK(log.steps[5]->trees[1].info->asset == subA);
    CHECK(log.steps[5]->run == 2);
}

// 17.1절: 하위 트리를 떠나려고 latent 중단을 기다리는 동안 멈추면 그 트리는 아직 쌓여 있다. 떠난
// 트리는 중단이 끝난 뒤의 단계에 붙는다.
TEST(BehaviorTreeSteps_PauseWhileLeaving) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Run(→ Sub), Last(latent)]
    // Sub: SubRoot(selector) [A(latent, 중단도 latent, D Self)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main, "Run");
    const ObjectHandle subRoot = scene.Node<BtSelector>(sub, "SubRoot");
    const ObjectHandle a = MakeTask(scene, sub, "A", ai_fixture::TestNotifyTick);
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, run));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "Last")));
    REQUIRE(scene.SetSubtree(run, sub));
    REQUIRE(scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(subRoot, a));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, sub, "D", BtFlowAbortMode::Self)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("A").abortResult = BtNodeResult::InProgress;
    scene.control.For("Last").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);
    REQUIRE(built.Value()->TemplateCount() == 2);
    const BtRuntimeNode* const guard = FindRuntimeNode(*built.Value()->Template(1), "D");
    REQUIRE(guard != nullptr);
    const auto& decorator = *static_cast<const BtRuntimeDecorator*>(guard);

    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    REQUIRE(world.Listen(log));
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.WaitForSteps(log, 2));
    ExpectStep(log, 1, "Root>Run / SubRoot>A +D | SubRoot!", __LINE__);

    scene.control.For("D").condition = false;
    CHECK(world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        decorator.ConditionalFlowAbort(value, BtDecoratorAbortRequest::ConditionResultChanged);
    }));
    REQUIRE(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Abort) == 1;
    }));
    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept { value.PauseLogic("test"); }));
    REQUIRE(log.steps.Size() == 3);
    ExpectStep(log, 2, "Root>Run / SubRoot>A +D | D!", __LINE__);
    CHECK(log.steps[2]->isPaused);
    CHECK(log.steps[2]->StackSize() == 2);

    CHECK(world.On(brain,
                   [](BehaviorTreeComponent& value) noexcept { (void)value.ResumeLogic("test"); }));
    scene.control.For("A").finishAbortOnTick = true;
    REQUIRE(world.WaitForSteps(log, 4));
    ExpectStep(log, 3, "Root>Last / left (SubRoot) | D! A- SubRoot-", __LINE__);
    CHECK(log.steps[3]->StackSize() == 1);
}

// 17.2절: 듣는 이가 없으면 단계가 없다. 도는 중에 듣기 시작하고 그만둘 수 있고, 실행은 같다.
TEST(BehaviorTreeSteps_Listening) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(sequence) [A(latent), B(latent), C(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    const char* const names[] = {"A", "B", "C"};
    for (const char* const name : names) {
        REQUIRE(scene.AddChild(root, MakeTask(scene, tree, name, ai_fixture::TestNotifyTick)));
        scene.control.For(name).result = BtNodeResult::InProgress;
    }

    auto built = scene.Build(tree);
    REQUIRE(built);

    StepLog log;
    StepLog paused;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value(), BtExecutionMode::SingleRun));
    world.Frames(2);
    CHECK(world.Status(brain, "A") == BtTaskStatus::Active);

    // 두 번 더해도 한 번만 받는다.
    REQUIRE(world.Listen(log));
    REQUIRE(world.Listen(log));
    world.Frames(2);
    CHECK(log.steps.IsEmpty());
    scene.control.For("A").finishOnTick = true;
    REQUIRE(world.WaitForSteps(log, 1));
    ExpectStep(log, 0, "Root>B | A+", __LINE__);
    CHECK(log.steps[0]->number == 1);
    CHECK(log.steps[0]->run == 1);

    world.StopListening(log);
    scene.control.For("B").finishOnTick = true;
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("C", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(log.steps.Size() == 1);

    // 멈추는 순간에 듣고 있으면 그 자리를 받는다.
    REQUIRE(world.Listen(paused));
    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept { value.PauseLogic("test"); }));
    REQUIRE(paused.steps.Size() == 1);
    ExpectStep(paused, 0, "Root>C", __LINE__);
    CHECK(paused.steps[0]->number == 2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! B! C!", __LINE__);
}

// 17.2절: 어느 할당이 실패해도 그 단계만 없고, 받은 단계는 온전하다.
TEST(BehaviorTreeSteps_AllocationFailure) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(sequence, S) [W(기다리기)]
    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, "Count", BlackboardKeyKind::Int));
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    REQUIRE(scene.AddService<BtCompositeNode>(root, MakeService(scene, tree, "S", 10.0f, 0.0f)));
    REQUIRE(scene.AddChild(root, scene.Node<BtTaskWait>(tree, "W")));
    auto built = scene.Build(tree);
    REQUIRE(built);

    SystemAllocator system;
    NFailAllocator failing(system);
    StepLog log;
    StepWorld world(log.allocator);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain(true);
    REQUIRE(!StartBlackboard(world, brain, built.Value()).IsNull());
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil(
        [&]() noexcept { return world.Status(brain, "W") == BtTaskStatus::Active; }));
    REQUIRE(world.Listen(log));

    const BtRuntimeNode* const service = FindRuntimeNode(*built.Value()->Template(0), "S");
    const BtRuntimeNode* const waiting = FindRuntimeNode(*built.Value()->Template(0), "W");
    REQUIRE(service != nullptr);
    REQUIRE(waiting != nullptr);
    const auto& task = *static_cast<const BtRuntimeTask*>(waiting);

    // 단계 하나를 손으로 모아 낸다.
    const auto record = [&](detail::BehaviorTreeStepWriter& writer,
                            const BehaviorTreeComponent& owner, uint64 number) noexcept {
        writer.AddRequest(*service, 0, true);
        writer.AddResult(*service, 0, BtNodeResult::Failed);
        writer.AddForbidden(*service, 0);
        writer.LeaveTree(owner, 0);
        writer.ReadBlackboard(owner);
        writer.Begin(owner, number, 1, true);
        writer.UpdateValues(owner, task, 0);
        writer.Publish(owner);
    };
    constexpr StringView Expected = "Root>W +S | S! S- S- / left (Root) | S! S- S-";
    constexpr uint64 MaxAttempts = 256;
    uint64 failures = 0;
    bool isDone = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !isDone; ++attempt) {
        log.steps.Clear();
        CHECK(world.On(brain, [&](BehaviorTreeComponent& owner) noexcept {
            detail::BehaviorTreeStepWriter writer(failing);
            failing.FailOnAttempt(attempt);
            record(writer, owner, 1);
            isDone = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (!isDone) {
                ++failures;
            }

            if (!log.steps.IsEmpty()) {
                CHECK(log.steps[0]->number == 1);
                ExpectStep(log, 0, Expected, __LINE__);
                CHECK(!StepValue(log.steps[0]->trees[0], "W").IsEmpty());
                CHECK(log.steps[0]->blackboard && log.steps[0]->blackboard->keys.Size() == 1);
                log.steps.Clear();
            } else {
                CHECK(!isDone);
            }

            // 다음 단계는 온다.
            record(writer, owner, 2);
            CHECK(log.steps.Size() == 1);
            ExpectStep(log, 0, Expected, __LINE__);
            log.steps.Clear();
        }));
    }

    CHECK(isDone);
    CHECK(failures > 0);
    CHECK(logs.Count(LogLevel::Warning, LostStepTemplate) > 0);
}

} // namespace ai_behavior_tree_step_tests_file

} // namespace rocks::test::ai_bt_run
#endif
