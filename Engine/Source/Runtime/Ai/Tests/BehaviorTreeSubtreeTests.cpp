#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>

// 하위 트리·동적 하위 트리·일시 정지·자원 잠금 실행 시험이다(Docs/Design/AiRuntime 6.9절, CR31
// AI2d1). 시험 공용 World·노드 도우미는 BehaviorTreeRunSupport.h다.
namespace rocks::test::ai_bt_run {

namespace ai_behavior_tree_subtree_tests_file {

namespace {

// 동적 하위 트리 태그다(엔진 사전이 C++ 선언 태그를 넣는다 — TagDictionary 4절).
ROCKS_DEFINE_TAG(AiSubtreeTestCombatTag, "AiSubtreeTest.Combat");
ROCKS_DEFINE_TAG(AiSubtreeTestMeleeTag, "AiSubtreeTest.Combat.Melee");
ROCKS_DEFINE_TAG(AiSubtreeTestOtherTag, "AiSubtreeTest.Other");

constexpr const char* MissingAssetTemplate =
    "Behavior tree ({Asset}) task ({Node}) is missing its behavior asset";
constexpr const char* NoRootSubtreeTemplate =
    "Behavior tree ({Asset}) can't run subtree ({Subtree}): the tree has no root node";
constexpr const char* ParentRefusedTemplate =
    "Behavior tree ({Asset}) can't run subtree ({Subtree}): parent of active node does not allow "
    "it ({Node})";
constexpr const char* StackLimitTemplate =
    "Behavior tree ({Asset}) can't run subtree ({Subtree}): instance stack limit ({Limit}) reached";
constexpr const char* ReplacedSubtreeTemplate =
    "Replaced subtree in {Node} with {Subtree} (tag: {Tag})";
constexpr const char* InjectFailedSubtreeTemplate =
    "Failed to inject subtree {Subtree} at tag {Tag}";
constexpr const char* NoDictionaryTemplate =
    "Behavior tree ({Asset}) can't match dynamic subtree tags: the world has no tag dictionary";
constexpr const char* NoBehaviorAssetTemplate =
    "Behavior tree ({Asset}) dynamic subtree task ({Node}) executed with no behavior asset";
constexpr const char* RootDecoratorsTemplate =
    "Behavior tree ({Asset}) dynamic subtree task ({Node}) executed with a behavior asset "
    "({Subtree}) containing root level decorators. These decorators will be ignored by design.";
constexpr const char* PausedTemplate = "Execution updates: PAUSED ({Reason})";
constexpr const char* ResumedTemplate = "Execution updates: RESUMED ({Reason})";
constexpr const char* RestartOnUnlockTemplate = "Scheduling Logic Restart on next brain unlocking";

usize StackSize(BtWorld& world, ObjectHandle brain) noexcept {
    auto size = world.On(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.InstanceStackSize(); });
    return size ? size.Value() : 0;
}

// stack 어느 instance든 name 노드 memory 앞 칸이다(없으면 Max).
uint32 StackCounter(BtWorld& world, ObjectHandle brain, StringView name) noexcept {
    auto counter = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        for (usize index = 0; index < value.InstanceStackSize(); ++index) {
            const BtInstance* instance = value.Instance(index);
            const BtRuntimeNode* node = FindRuntimeNode(*instance->tree, name);
            if (node != nullptr) {
                return ai_fixture::ReadTestCounter(
                    value.NodeMemory(*node, static_cast<int32>(index)));
            }
        }

        return NumericLimits<uint32>::Max();
    });
    return counter ? counter.Value() : NumericLimits<uint32>::Max();
}

bool BrainPaused(BtWorld& world, ObjectHandle brain) noexcept {
    auto paused =
        world.On(brain, [](BehaviorTreeComponent& value) noexcept { return value.IsPaused(); });
    return paused && paused.Value();
}

// brain blackboard의 관찰자 통지가 멈췄는가.
bool BoardPaused(BtWorld& world, ObjectHandle brain) noexcept {
    auto board =
        world.On(brain, [](BehaviorTreeComponent& value) noexcept { return value.Blackboard(); });
    if (!board || board.Value().IsNull()) {
        return false;
    }

    auto paused = world.Current().With<BlackboardComponent>(
        board.Value(),
        [](BlackboardComponent& value) noexcept { return value.AreObserverNotificationsPaused(); });
    return paused && paused.Value();
}

// Root(sequence) [A(latent, tick으로 끝냄), B(latent)] — 일시 정지·잠금 시험 트리다.
Result<SharedPtr<const BehaviorTreeTemplateSet>>
BuildPauseTree(ai_bt_test::TreeEnv& scene) noexcept {
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    if (!scene.SetRoot(tree, root) ||
        !scene.AddChild(root, MakeTask(scene, tree, "A", ai_fixture::TestNotifyTick)) ||
        !scene.AddChild(root, MakeTask(scene, tree, "B"))) {
        return Result<SharedPtr<const BehaviorTreeTemplateSet>>::Failure(
            ErrorCode::InvalidArgument);
    }

    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    return scene.Build(tree);
}

} // namespace

// 6.2절: 하위 트리 task가 instance를 올리고, 하위 트리가 끝나면 내리고 결과가 부모 composite로
// 간다. 정적 하위 트리의 뿌리 decorator는 부모 가지를 막는다.
TEST(BehaviorTreeRun_SubtreePushPop) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Run(→ Sub, Gate 주입), T]
    // Sub: SubRoot(sequence, 뿌리 decorator Gate) [A, B]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main, "Run");
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub, "SubRoot");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, run));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "T")));
    REQUIRE(scene.SetSubtree(run, sub));
    REQUIRE(scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, "A", ai_fixture::TestNotifyTick)));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, "B")));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(subRoot, MakeDecorator(scene, sub, "Gate")));
    scene.control.For("A").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());

    // 하위 트리가 성공하면 Selector가 끝난다(T는 돌지 않는다).
    const ObjectHandle first = world.SpawnBrain();
    REQUIRE(world.StartTree(first, built.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(StackSize(world, first) == 2);
    CHECK(world.ActiveTasksAre(first, "A"));
    scene.control.For("A").finishOnTick = true;
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(first); }));
    ExpectTrace(scene.events, ExecuteBit, "A! B!", __LINE__);

    // 하위 트리가 실패하면 Selector가 T로 간다(내린 뒤 부모 instance에서 잇는다).
    scene.events.Clear();
    scene.control.For("B").result = BtNodeResult::Failed;
    scene.control.For("T").result = BtNodeResult::InProgress;
    const ObjectHandle second = world.SpawnBrain();
    REQUIRE(world.StartTree(second, built.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("T", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit, "A! B! T!", __LINE__);
    CHECK(StackSize(world, second) == 1);
    CHECK(world.ActiveTasksAre(second, "T"));

    // 주입된 뿌리 decorator가 거짓이면 하위 트리 가지를 건너뛴다.
    scene.events.Clear();
    scene.control.For("Gate").condition = false;
    const ObjectHandle third = world.SpawnBrain();
    REQUIRE(world.StartTree(third, built.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("T", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit, "T!", __LINE__);
}

// 6.2절: 하위 트리 task 실행 중 높은 우선순위 중단이 instance를 내리고(하위 뿌리 service 해제),
// 다시 들어가면 보관 memory를 RestoreSubtree로 되살린다.
TEST(BehaviorTreeRun_SubtreeAbortRestore) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Hi(latent, DH Both), Run(→ Sub)]
    // Sub: SubRoot(sequence, service SV) [S(latent, memory 4)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle hi = MakeTask(scene, main, "Hi");
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main, "Run");
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub, "SubRoot");
    const ObjectHandle s = MakeTask(scene, sub, "S");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, hi));
    REQUIRE(scene.AddChild(root, run));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        hi, MakeDecorator(scene, main, "DH", BtFlowAbortMode::Both)));
    REQUIRE(scene.SetSubtree(run, sub));
    REQUIRE(scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(subRoot, s));
    REQUIRE(scene.AddService<BtCompositeNode>(
        subRoot, MakeService(scene, sub, "SV", 10.0f, 0.0f, RelevantNotify)));
    SetMemory(scene, s, sizeof(uint32));
    scene.control.For("Hi").result = BtNodeResult::InProgress;
    scene.control.For("S").result = BtNodeResult::InProgress;
    scene.control.For("DH").condition = false;
    auto built = scene.Build(main);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("S", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(StackSize(world, brain) == 2);
    CHECK(StackCounter(world, brain, "S") == 1);

    // 앞 가지가 열리면 S를 중단하고 하위 instance를 내린다.
    scene.control.For("DH").condition = true;
    CHECK(world.FlowAbort(brain, "DH"));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("Hi", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(StackSize(world, brain) == 1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "S! Sx Hi!", __LINE__);

    // 앞 가지가 닫히면 Hi를 중단하고 하위 트리로 다시 들어간다(보관 memory를 되살린다).
    scene.control.For("DH").condition = false;
    CHECK(world.FlowAbort(brain, "DH"));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("S", ai_fixture::TestEventKind::Execute) == 2;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "S! Sx Hi! Hix S!", __LINE__);
    ExpectTrace(scene.events, BecomeBit | CeaseBit, "SV+ SV- SV+", __LINE__);
    CHECK(StackSize(world, brain) == 2);
    CHECK(StackCounter(world, brain, "S") == 2);
    CHECK(scene.events.CountOf("S", ai_fixture::TestEventKind::InitializeMemory) == 2);
    CHECK(scene.events.LastDetail("S", ai_fixture::TestEventKind::InitializeMemory) ==
          static_cast<int32>(BtMemoryInit::RestoreSubtree));
}

// 6.2절: push 거절 — 빈 하위 트리 참조, 뿌리 없는 하위 트리, 병렬 main 가지, 순환 하위 트리의
// stack 상한. 모두 원인 로그 뒤 task가 Failed다.
TEST(BehaviorTreeRun_SubtreePushRefused) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Empty(참조 없음), NoRoot(→ 뿌리 없는 트리), P(parallel) [RunP(→ Sub),
    // W(latent)], T(latent)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle noRoot = scene.Tree(2);
    const ObjectHandle sub = scene.Tree(3);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle empty = scene.Node<BtTaskRunBehavior>(main, "Empty");
    const ObjectHandle runNoRoot = scene.Node<BtTaskRunBehavior>(main, "NoRoot");
    const ObjectHandle parallel = scene.Node<BtSimpleParallel>(main, "P");
    const ObjectHandle runParallel = scene.Node<BtTaskRunBehavior>(main, "RunP");
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub, "SubRoot");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, empty));
    REQUIRE(scene.AddChild(root, runNoRoot));
    REQUIRE(scene.AddChild(root, parallel));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "T")));
    REQUIRE(scene.AddChild(parallel, runParallel));
    REQUIRE(scene.AddChild(parallel, MakeTask(scene, main, "W")));
    REQUIRE(scene.SetSubtree(runNoRoot, noRoot));
    REQUIRE(scene.SetSubtree(runParallel, sub));
    REQUIRE(scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, "A")));
    scene.control.For("T").result = BtNodeResult::InProgress;
    scene.control.For("W").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("T", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(logs.Count(LogLevel::Error, MissingAssetTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, NoRootSubtreeTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, ParentRefusedTemplate) == 1);
    CHECK(scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 0);
    CHECK(StackSize(world, brain) == 1);

    // Loop: LoopRoot(sequence) [Self(→ Loop)] — 단일 실행이 stack 상한에서 한 번 실패하고 끝난다.
    const ObjectHandle loop = scene.Tree(4);
    const ObjectHandle loopRoot = scene.Node<BtSequence>(loop, "LoopRoot");
    const ObjectHandle self = scene.Node<BtTaskRunBehavior>(loop, "Self");
    REQUIRE(scene.SetRoot(loop, loopRoot));
    REQUIRE(scene.AddChild(loopRoot, self));
    REQUIRE(scene.SetSubtree(self, loop));
    auto loopBuilt = scene.Build(loop);
    REQUIRE(loopBuilt);
    const ObjectHandle looping = world.SpawnBrain();
    REQUIRE(world.StartTree(looping, loopBuilt.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(looping); },
                         static_cast<int>(BehaviorTreeComponent::MaxInstanceStackSize) * 4));
    CHECK(logs.Count(LogLevel::Error, StackLimitTemplate) == 1);
}

// 6.3절: 동적 하위 트리 — 기본 트리, 부모 태그로 교체와 활성 task 재실행, 같은 트리·맞지 않는
// 태그는 false, 트리 없음, 뿌리 decorator Error, 시작 노드 범위, 정리 뒤 기본값, 사전 없음.
TEST(BehaviorTreeRun_DynamicSubtree) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    BtWorld world;
    REQUIRE(world.Start());
    const tags::TagDictionary* dictionary = world.Current().Tags();
    REQUIRE(dictionary != nullptr);
    const tags::TagId combat = dictionary->Find("AiSubtreeTest.Combat");
    const tags::TagId melee = dictionary->Find("AiSubtreeTest.Combat.Melee");
    const tags::TagId other = dictionary->Find("AiSubtreeTest.Other");
    REQUIRE(combat.IsValid() && melee.IsValid() && other.IsValid());

    // Main: Root(selector) [Dyn(Melee, 기본 SubA), T(latent)]
    // SubA: RootA(sequence) [A(latent)] / SubB: RootB(sequence, 뿌리 decorator GB) [B(latent)]
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle subA = scene.Tree(2);
    const ObjectHandle subB = scene.Tree(3);
    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle dyn = scene.Node<BtTaskRunBehaviorDynamic>(main, "Dyn");
    const ObjectHandle rootA = scene.Node<BtSequence>(subA, "RootA");
    const ObjectHandle rootB = scene.Node<BtSequence>(subB, "RootB");
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, dyn));
    REQUIRE(scene.AddChild(root, MakeTask(scene, main, "T")));
    REQUIRE(scene.SetDefaultSubtree(dyn, subA));
    scene.Get<BtTaskRunBehaviorDynamic>(dyn)->injectionTag.id = dictionary->IdOf(melee);
    REQUIRE(scene.SetRoot(subA, rootA));
    REQUIRE(scene.AddChild(rootA, MakeTask(scene, subA, "A")));
    REQUIRE(scene.SetRoot(subB, rootB));
    REQUIRE(scene.AddChild(rootB, MakeTask(scene, subB, "B")));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(rootB, MakeDecorator(scene, subB, "GB")));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    scene.control.For("T").result = BtNodeResult::InProgress;
    auto built = scene.Build(main);
    REQUIRE(built);
    auto builtB = scene.Build(subB);
    REQUIRE(builtB);

    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 1;
    }));

    auto inject = [&](tags::TagId tag, const SharedPtr<const BehaviorTreeTemplateSet>& set,
                      bool fromSubtreeRoot = false) noexcept {
        auto changed = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BtInstance* top = value.Instance(value.InstanceStackSize() - 1);
            return value.SetDynamicSubtree(tag, set, fromSubtreeRoot ? top->rootNode : nullptr);
        });
        return changed && changed.Value();
    };

    // 부모 태그 Combat이 Melee task와 맞는다: 실행 중 A를 중단하고 SubB로 다시 실행한다. SubB 뿌리
    // decorator는 쓰지 않는다(Error).
    CHECK(inject(combat, builtB.Value()));
    CHECK(logs.Count(LogLevel::Info, ReplacedSubtreeTemplate) == 1);
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("B", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B!", __LINE__);
    CHECK(logs.Count(LogLevel::Error, RootDecoratorsTemplate) == 1);
    CHECK(scene.events.CountOf("GB", ai_fixture::TestEventKind::Condition) == 0);

    // 같은 트리·맞지 않는 태그·하위 트리 뿌리 아래(동적 task 없음)는 바꾸지 않는다.
    CHECK(!inject(melee, builtB.Value()));
    CHECK(!inject(other, built.Value()));
    CHECK(!inject(combat, built.Value(), true));
    CHECK(logs.Count(LogLevel::Info, InjectFailedSubtreeTemplate) == 3);

    // 트리 없음: 다시 실행한 task가 Warning 뒤 실패하고 Selector가 T로 간다.
    CHECK(inject(melee, SharedPtr<const BehaviorTreeTemplateSet>()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("T", ai_fixture::TestEventKind::Execute) == 1;
    }));
    CHECK(logs.Count(LogLevel::Warning, NoBehaviorAssetTemplate) == 1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B! Bx T!", __LINE__);

    // 정리하면 할당이 기본값으로 돌아간다.
    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept { value.Cleanup(); }));
    scene.events.Clear();
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit, "A!", __LINE__);

    // World 밖 component는 태그 사전이 없다.
    BehaviorTreeComponent standalone(world.allocator);
    auto noDictionary = standalone.SetDynamicSubtree(combat, builtB.Value());
    CHECK(!noDictionary && noDictionary.Error() == ErrorCode::NotReady);
    CHECK(logs.Count(LogLevel::Error, NoDictionaryTemplate) == 1);
}

// 6.4절: 멈춘 동안 실행 요청·Tick이 쉬고 blackboard 통지가 멈춘다. 다시 이으면 Tick이 돌아온다.
TEST(BehaviorTreeRun_PauseResume) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    auto built = BuildPauseTree(scene);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain(true);
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 1;
    }));

    CHECK(world.On(brain, [](BehaviorTreeComponent& value) noexcept {
        value.PauseLogic(StringView("test"));
    }));
    CHECK(BrainPaused(world, brain));
    CHECK(BoardPaused(world, brain));
    CHECK(logs.Count(LogLevel::Info, PausedTemplate) == 1);
    auto running =
        world.On(brain, [](BehaviorTreeComponent& value) noexcept { return value.IsRunning(); });
    CHECK(running && !running.Value());

    // 멈춘 동안 A는 Tick되지 않아 끝나지 않는다.
    const auto ticksBeforePause = scene.events.CountOf("A", ai_fixture::TestEventKind::TickTask);
    scene.control.For("A").finishOnTick = true;
    world.Frames(5);
    CHECK(scene.events.CountOf("A", ai_fixture::TestEventKind::TickTask) == ticksBeforePause);
    CHECK(scene.events.CountOf("B", ai_fixture::TestEventKind::Execute) == 0);

    auto resumed = world.On(brain, [](BehaviorTreeComponent& value) noexcept {
        return value.ResumeLogic(StringView("test"));
    });
    CHECK(resumed && resumed.Value() == AiLogicResuming::Continue);
    CHECK(!BrainPaused(world, brain));
    CHECK(!BoardPaused(world, brain));
    CHECK(logs.Count(LogLevel::Info, ResumedTemplate) == 1);
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("B", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit, "A! B!", __LINE__);
}

// 6.5절: 자원 잠금이 판단을 멈추고(처음 잠금만), 모두 풀리면 다시 잇는다. 해제 때 다시 시작 요청은
// 이어 가지 않고 처음부터 다시 시작한다. 강제 해제는 모두 푼다.
TEST(BehaviorTreeRun_ResourceLock) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    auto built = BuildPauseTree(scene);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain(true);
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 1;
    }));

    auto lock = [&](AiRequestPriority priority) noexcept {
        CHECK(world.On(brain, [priority](BehaviorTreeComponent& value) noexcept {
            value.LockResource(priority);
        }));
    };
    auto clear = [&](AiRequestPriority priority) noexcept {
        CHECK(world.On(brain, [priority](BehaviorTreeComponent& value) noexcept {
            value.ClearResourceLock(priority);
        }));
    };

    lock(AiRequestPriority::Logic);
    lock(AiRequestPriority::HardScript);
    CHECK(BrainPaused(world, brain));
    CHECK(logs.Count(LogLevel::Info, PausedTemplate) == 1);
    clear(AiRequestPriority::Logic);
    CHECK(BrainPaused(world, brain));
    clear(AiRequestPriority::HardScript);
    CHECK(!BrainPaused(world, brain));
    CHECK(logs.Count(LogLevel::Info, ResumedTemplate) == 1);

    // 해제 때 다시 시작: 쌓인 통지를 버리고 트리를 처음부터 다시 돈다(A 중단 뒤 다시 실행).
    lock(AiRequestPriority::Logic);
    CHECK(world.On(
        brain, [](BehaviorTreeComponent& value) noexcept { value.RequestLogicRestartOnUnlock(); }));
    CHECK(logs.Count(LogLevel::Info, RestartOnUnlockTemplate) == 1);
    clear(AiRequestPriority::Logic);
    CHECK(!BrainPaused(world, brain));
    CHECK(!BoardPaused(world, brain));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) == 2;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax A!", __LINE__);

    // 강제 해제.
    lock(AiRequestPriority::Logic);
    lock(AiRequestPriority::Ultimate);
    CHECK(world.On(brain,
                   [](BehaviorTreeComponent& value) noexcept { value.ForceUnlockResource(); }));
    auto locked = world.On(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.IsResourceLocked(); });
    CHECK(locked && !locked.Value());
    CHECK(!BrainPaused(world, brain));
}

} // namespace ai_behavior_tree_subtree_tests_file

} // namespace rocks::test::ai_bt_run
