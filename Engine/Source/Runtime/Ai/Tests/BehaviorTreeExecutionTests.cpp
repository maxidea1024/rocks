#include <Ai/Tests/BehaviorTreeTestSupport.h>

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtTaskNode.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.generated.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <AiTestFixtures/TestComposite.generated.h>
#include <AiTestFixtures/TestComposite.h>
#include <AiTestFixtures/TestMemoryShape.h>
#include <AiTestFixtures/TestNodeHooks.h>
#include <AiTestFixtures/TestService.generated.h>
#include <AiTestFixtures/TestService.h>
#include <AiTestFixtures/TestTask.generated.h>
#include <AiTestFixtures/TestTask.h>
#include <Core/Text/NamePool.h>
#include <Engine/Engine.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>

// behavior tree 실행 시험이다(Docs/Design/AiRuntime 4.13절, CR31 AI2b): World의 Actor에 붙인
// BehaviorTreeComponent가 fixture 노드 트리를 고정 delta로 돌린다. 시험 노드는 호출을
// TestEventLog에 남기고(이름 + 기호 — TestEventSymbols) TestControl 값대로 끝낸다.
namespace rocks::test {

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
ModuleLoader& ProcessModules() noexcept;

namespace ai_behavior_tree_execution_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
// 조건을 기다리는 프레임 상한이다(4초).
constexpr int MaxRunFrames = 240;
// 무작위 편차 시험의 seed다.
constexpr uint64 FirstSeed = 42;
constexpr uint64 OtherSeed = 7;
// 시간 비교 허용 폭(ms)이다(한 frame 남짓).
constexpr int32 FrameSlackMs = 20;

constexpr const char* StartFailedTemplate = "Behavior tree ({Asset}) can't be started: {Reason}";
constexpr const char* IncompatibleTemplate =
    "Behavior tree ({Asset}) uses blackboard ({Tree}) that isn't compatible with ({Component})";
constexpr const char* ReplacedTemplate = "Behavior tree ({Current}) is replaced by ({Next})";
constexpr const char* ForcedStopTemplate =
    "Behavior tree ({Asset}) stop was forced while tasks were aborting";
constexpr const char* LowerPriorityRestartTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) requesting restart has lower priority than "
    "current task ({Task})";

// --- 사건 mask ---

constexpr uint32 ExecuteBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Execute);
constexpr uint32 AbortBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Abort);
constexpr uint32 FinishedBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::TaskFinished);
constexpr uint32 BecomeBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::BecomeRelevant);
constexpr uint32 CeaseBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::CeaseRelevant);
constexpr uint32 TickNodeBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::TickNode);
constexpr uint32 SearchBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::SearchStart);
constexpr uint32 ActivationBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Activation);
constexpr uint32 DeactivationBit =
    ai_fixture::TestEventBit(ai_fixture::TestEventKind::Deactivation);
constexpr uint32 ProcessedBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Processed);
constexpr uint32 ConditionBit = ai_fixture::TestEventBit(ai_fixture::TestEventKind::Condition);
constexpr uint32 AuxiliaryBits = BecomeBit | CeaseBit | TickNodeBit | SearchBit;

constexpr uint32 RelevantNotify =
    ai_fixture::TestNotifyBecomeRelevant | ai_fixture::TestNotifyCeaseRelevant;

int32 ResultDetail(BtNodeResult result) noexcept {
    return static_cast<int32>(result);
}

// mask 사건 줄이 기대와 같은지 본다(다르면 실제 줄을 실패로 남긴다).
void ExpectTrace(const ai_fixture::TestEventLog& events, uint32 mask, StringView expected,
                 int line) noexcept {
    const ai_fixture::TestEventLog::Trace trace = events.Describe(mask);
    if (events.Overflowed() || !(trace.View() == expected)) {
        RecordFailure(trace.CString(), __FILE__, line);
    }
}

// --- 트리 만들기 ---

ObjectHandle MakeTask(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                      uint32 notify = 0) noexcept {
    const ObjectHandle task = scene.Node<ai_fixture::TestTask>(tree, name);
    ai_fixture::TestTask* data = scene.Get<ai_fixture::TestTask>(task);
    if (data != nullptr) {
        data->notify = notify;
    }

    return task;
}

ObjectHandle MakeService(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                         float interval, float deviation, uint32 notify = 0) noexcept {
    const ObjectHandle service = scene.Node<ai_fixture::TestService>(tree, name);
    ai_fixture::TestService* data = scene.Get<ai_fixture::TestService>(service);
    if (data != nullptr) {
        data->interval = interval;
        data->randomDeviation = deviation;
        data->notify = notify;
    }

    return service;
}

ObjectHandle MakeDecorator(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                           BtFlowAbortMode mode = BtFlowAbortMode::None,
                           uint32 notify = 0) noexcept {
    const ObjectHandle decorator = scene.Node<ai_fixture::TestDecorator>(tree, name);
    ai_fixture::TestDecorator* data = scene.Get<ai_fixture::TestDecorator>(decorator);
    if (data != nullptr) {
        data->flowAbortMode = mode;
        data->notify = notify;
    }

    return decorator;
}

void SetMemory(ai_bt_test::TreeEnv& scene, ObjectHandle node, uint32 bytes) noexcept {
    if (auto* task = scene.Get<ai_fixture::TestTask>(node); task != nullptr) {
        task->memorySize = bytes;
    } else if (auto* decorator = scene.Get<ai_fixture::TestDecorator>(node); decorator != nullptr) {
        decorator->memorySize = bytes;
    } else if (auto* service = scene.Get<ai_fixture::TestService>(node); service != nullptr) {
        service->memorySize = bytes;
    } else if (auto* composite = scene.Get<ai_fixture::TestComposite>(node); composite != nullptr) {
        composite->memorySize = bytes;
    }
}

// 시험 노드 이름의 실행 노드다(없으면 null).
const BtRuntimeNode* FindRuntimeNode(const BehaviorTreeTemplate& tree, StringView name) noexcept {
    for (usize index = 0; index < tree.NodeCount(); ++index) {
        if (tree.Node(index)->NodeName() == name) {
            return tree.Node(index);
        }
    }

    return nullptr;
}

// --- World ---

struct BtWorld {
    BtWorld() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        return engine->Initialize(config);
    }

    ~BtWorld() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(engine->RunFrame());
        }
    }

    // done이 참이 될 때까지 frame을 돌린다(상한이면 거짓).
    template <class Predicate>
    bool RunUntil(Predicate&& done, int limit = MaxRunFrames) noexcept {
        for (int frame = 0; frame < limit; ++frame) {
            if (done()) {
                return true;
            }

            Frames(1);
        }

        return done();
    }

    // 새 Actor에 BehaviorTreeComponent를 붙인다(withBlackboard면 BlackboardComponent를 먼저).
    ObjectHandle SpawnBrain(bool withBlackboard = false) noexcept {
        auto actor = Current().SpawnActor<Actor>();
        return actor ? AddBrain(actor.Value(), withBlackboard) : ObjectHandle{};
    }

    ObjectHandle AddBrain(ObjectHandle actor, bool withBlackboard = false) noexcept {
        World& world = Current();
        if (withBlackboard && !world.AddComponent<BlackboardComponent>(actor)) {
            return {};
        }

        auto added = world.AddComponent<BehaviorTreeComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Function>
    auto On(ObjectHandle brain, Function&& function) noexcept {
        return Current().With<BehaviorTreeComponent>(brain, Forward<Function>(function));
    }

    Result<void> StartTree(ObjectHandle brain, const SharedPtr<const BehaviorTreeTemplateSet>& set,
                           BtExecutionMode mode = BtExecutionMode::Looped) noexcept {
        return On(brain, [&](BehaviorTreeComponent& value) noexcept {
            return value.StartTree(set, mode);
        });
    }

    void StopTree(ObjectHandle brain, BtStopMode mode = BtStopMode::Safe) noexcept {
        CHECK(On(brain, [mode](BehaviorTreeComponent& value) noexcept { value.StopTree(mode); }));
    }

    void RestartTree(ObjectHandle brain) noexcept {
        CHECK(On(brain, [](BehaviorTreeComponent& value) noexcept { value.RestartTree(); }));
    }

    bool Started(ObjectHandle brain) noexcept {
        auto started = On(brain, [](BehaviorTreeComponent& value) noexcept {
            return value.TreeHasBeenStarted();
        });
        return started && started.Value();
    }

    bool Ticking(ObjectHandle brain) noexcept {
        auto ticking =
            On(brain, [](BehaviorTreeComponent& value) noexcept { return value.IsTickEnabled(); });
        return ticking && ticking.Value();
    }

    // 실행 중인 트리 노드 name의 memory 앞 칸 수다(없으면 Max).
    uint32 Counter(ObjectHandle brain, StringView name) noexcept {
        auto counter = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            const int32 instance = node != nullptr ? value.FindInstanceContainingNode(*node) : -1;
            const uint8* memory = instance >= 0 ? value.NodeMemory(*node, instance) : nullptr;
            return memory != nullptr ? ai_fixture::ReadTestCounter(memory)
                                     : NumericLimits<uint32>::Max();
        });
        return counter ? counter.Value() : NumericLimits<uint32>::Max();
    }

    // 보조 노드 name이 활성 목록에 있는가.
    bool AuxActive(ObjectHandle brain, StringView name) noexcept {
        auto active = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            return node != nullptr &&
                   (node->Kind() == BtRuntimeNodeKind::Decorator ||
                    node->Kind() == BtRuntimeNodeKind::Service) &&
                   value.IsAuxNodeActive(*static_cast<const BtRuntimeAuxiliary*>(node));
        });
        return active && active.Value();
    }

    // 실행 중인 트리 decorator name의 ConditionalFlowAbort를 부른다(찾았는가).
    bool FlowAbort(ObjectHandle brain, StringView name,
                   BtDecoratorAbortRequest request =
                       BtDecoratorAbortRequest::ConditionResultChanged) noexcept {
        auto called = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            if (node == nullptr || node->Kind() != BtRuntimeNodeKind::Decorator) {
                return false;
            }

            static_cast<const BtRuntimeDecorator*>(node)->ConditionalFlowAbort(value, request);
            return true;
        });
        return called && called.Value();
    }

    // 실행 중인 트리 task name의 상태다(없으면 Inactive).
    BtTaskStatus Status(ObjectHandle brain, StringView name) noexcept {
        auto status = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            return node != nullptr && node->Kind() == BtRuntimeNodeKind::Task
                       ? value.TaskStatus(*static_cast<const BtRuntimeTask*>(node))
                       : BtTaskStatus::Inactive;
        });
        return status ? status.Value() : BtTaskStatus::Inactive;
    }

    // DescribeActiveTasks가 expected와 같은가.
    bool ActiveTasksAre(ObjectHandle brain, StringView expected) noexcept {
        auto same = On(brain, [&](BehaviorTreeComponent& value) noexcept {
            String text(allocator);
            return value.DescribeActiveTasks(text).IsOk() && text.View() == expected;
        });
        return same && same.Value();
    }

    Name Intern(StringView text) noexcept {
        NamePool* names = Current().Objects().Names();
        auto interned =
            names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
        return interned ? interned.Value() : Name{};
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// name 노드의 TickNode 기록 시간(ms)들이다.
struct TickTimes {
    static constexpr usize Capacity = 64;

    bool operator==(const TickTimes& other) const noexcept {
        if (count != other.count) {
            return false;
        }

        for (usize index = 0; index < count; ++index) {
            if (values[index] != other.values[index]) {
                return false;
            }
        }

        return true;
    }

    int32 values[Capacity]{};
    usize count = 0;
};

TickTimes CollectTickTimes(const ai_fixture::TestEventLog& events, StringView name) noexcept {
    TickTimes times;
    for (usize index = 0; index < events.Count() && times.count < TickTimes::Capacity; ++index) {
        const ai_fixture::TestEventLog::Event& event = events.At(index);
        if (event.kind == ai_fixture::TestEventKind::TickNode && event.Node() == name) {
            times.values[times.count++] = event.detail;
        }
    }

    return times;
}

} // namespace

// 4.13절: Selector는 성공한 자식에서, Sequence는 실패한 자식에서 멈추고 결과를 부모에 전한다. 끝난
// task는 다음 Tick에 이어 탐색한다. 단일 실행은 끝나면 멈추고(Tick 꺼짐), 반복은 뿌리부터 다시
// 한다.
TEST(BehaviorTreeRun_SelectorSequence) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [Seq(sequence) [A, B(실패), X], C]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle seq = scene.Node<BtSequence>(tree, "Seq");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, seq));
    REQUIRE(scene.AddChild(seq, MakeTask(scene, tree, "A", ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddChild(seq, MakeTask(scene, tree, "B", ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddChild(seq, MakeTask(scene, tree, "X", ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "C", ai_fixture::TestNotifyTaskFinished)));
    scene.control.For("B").result = BtNodeResult::Failed;
    auto built = scene.Build(tree);
    REQUIRE(built);

    // Pick(selector) [D, E]
    const ObjectHandle pickTree = scene.Tree(2);
    const ObjectHandle pick = scene.Node<BtSelector>(pickTree, "Pick");
    REQUIRE(scene.SetRoot(pickTree, pick));
    REQUIRE(scene.AddChild(pick, MakeTask(scene, pickTree, "D")));
    REQUIRE(scene.AddChild(pick, MakeTask(scene, pickTree, "E")));
    auto pickBuilt = scene.Build(pickTree);
    REQUIRE(pickBuilt);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle single = world.SpawnBrain();
    REQUIRE(!single.IsNull());
    CHECK(!world.Ticking(single));
    REQUIRE(world.StartTree(single, built.Value(), BtExecutionMode::SingleRun));
    CHECK(world.Started(single));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(single); }));
    ExpectTrace(scene.events, ExecuteBit | FinishedBit, "A! Af B! Bf C! Cf", __LINE__);
    CHECK(scene.events.LastDetail("A", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Succeeded));
    CHECK(scene.events.LastDetail("B", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Failed));
    CHECK(!world.Ticking(single));

    // 반복은 끝나면 뿌리부터 다시 한다.
    scene.events.Clear();
    const ObjectHandle looped = world.SpawnBrain();
    REQUIRE(world.StartTree(looped, built.Value(), BtExecutionMode::Looped));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("C", ai_fixture::TestEventKind::Execute) == 2;
    }));
    ExpectTrace(scene.events, ExecuteBit, "A! B! C! A! B! C!", __LINE__);
    CHECK(world.Started(looped));
    world.StopTree(looped);
    CHECK(!world.Started(looped));

    scene.events.Clear();
    const ObjectHandle picker = world.SpawnBrain();
    REQUIRE(world.StartTree(picker, pickBuilt.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(picker); }));
    ExpectTrace(scene.events, ExecuteBit, "D!", __LINE__);
}

// 4.13절: decorator 조건과 반전(조건 기록은 반전 전 값), 연산 없음은 모두 허락해야 하고(처음
// 거짓에서 멈춤), And·Or·Not은 고정 결과 뒤 decorator를 부르지 않는다. 실패한 활성은
// Processed(Failed)를 알리고, 고른 가지는 Activation, 끝난 가지는 Processed·Deactivation을 받는다.
TEST(BehaviorTreeRun_DecoratorLogic) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [M(N1 참, N2 거짓, N3 참), K(Inv 거짓·반전)]
    const ObjectHandle plainTree = scene.Tree(1);
    const ObjectHandle plainRoot = scene.Node<BtSelector>(plainTree, "Root");
    REQUIRE(scene.SetRoot(plainTree, plainRoot));
    const ObjectHandle m = MakeTask(scene, plainTree, "M");
    REQUIRE(scene.AddDecorator<BtTaskNode>(m, MakeDecorator(scene, plainTree, "N1")));
    REQUIRE(scene.AddDecorator<BtTaskNode>(m, MakeDecorator(scene, plainTree, "N2")));
    REQUIRE(scene.AddDecorator<BtTaskNode>(m, MakeDecorator(scene, plainTree, "N3")));
    const ObjectHandle k = MakeTask(scene, plainTree, "K");
    const ObjectHandle inverse = MakeDecorator(scene, plainTree, "Inv");
    scene.Get<ai_fixture::TestDecorator>(inverse)->inverseCondition = true;
    REQUIRE(scene.AddDecorator<BtTaskNode>(k, inverse));
    REQUIRE(scene.AddChild(plainRoot, m));
    REQUIRE(scene.AddChild(plainRoot, k));
    scene.control.For("N2").condition = false;
    scene.control.For("Inv").condition = false;
    auto plainBuilt = scene.Build(plainTree);
    REQUIRE(plainBuilt);

    // Ops(selector) [B(And: P 거짓, Q), C(Not: R 참), A(Or: X 거짓, Y 참)]
    const ObjectHandle opsTree = scene.Tree(2);
    const ObjectHandle opsRoot = scene.Node<BtSelector>(opsTree, "Ops");
    REQUIRE(scene.SetRoot(opsTree, opsRoot));
    const ObjectHandle b = MakeTask(scene, opsTree, "B");
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(b, MakeDecorator(scene, opsTree, "P", BtFlowAbortMode::None,
                                                        ai_fixture::TestNotifyProcessed)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(b, MakeDecorator(scene, opsTree, "Q")));
    REQUIRE(scene.AddOp<BtTaskNode>(b, BtDecoratorLogicOp::And, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(b, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.AddOp<BtTaskNode>(b, BtDecoratorLogicOp::Test, 1));
    const ObjectHandle c = MakeTask(scene, opsTree, "C");
    REQUIRE(scene.AddDecorator<BtTaskNode>(c, MakeDecorator(scene, opsTree, "R")));
    REQUIRE(scene.AddOp<BtTaskNode>(c, BtDecoratorLogicOp::Not, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(c, BtDecoratorLogicOp::Test, 0));
    const ObjectHandle a = MakeTask(scene, opsTree, "A");
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        a, MakeDecorator(scene, opsTree, "X", BtFlowAbortMode::None,
                         ai_fixture::TestNotifyActivation | ai_fixture::TestNotifyDeactivation |
                             ai_fixture::TestNotifyProcessed)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, opsTree, "Y")));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Or, 2));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.AddOp<BtTaskNode>(a, BtDecoratorLogicOp::Test, 1));
    REQUIRE(scene.AddChild(opsRoot, b));
    REQUIRE(scene.AddChild(opsRoot, c));
    REQUIRE(scene.AddChild(opsRoot, a));
    scene.control.For("P").condition = false;
    scene.control.For("X").condition = false;
    auto opsBuilt = scene.Build(opsTree);
    REQUIRE(opsBuilt);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle plain = world.SpawnBrain();
    REQUIRE(world.StartTree(plain, plainBuilt.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(plain); }));
    ExpectTrace(scene.events, ConditionBit | ExecuteBit, "N1? N2? Inv? K!", __LINE__);
    CHECK(scene.events.LastDetail("Inv", ai_fixture::TestEventKind::Condition) == 0);

    scene.events.Clear();
    const ObjectHandle ops = world.SpawnBrain();
    REQUIRE(world.StartTree(ops, opsBuilt.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(ops); }));
    ExpectTrace(scene.events,
                ConditionBit | ProcessedBit | ActivationBit | DeactivationBit | ExecuteBit,
                "P? Pp R? X? Y? Xa A! Xp Xd Xd", __LINE__);
    CHECK(scene.events.LastDetail("P", ai_fixture::TestEventKind::Processed) ==
          ResultDetail(BtNodeResult::Failed));
    CHECK(scene.events.LastDetail("X", ai_fixture::TestEventKind::Processed) ==
          ResultDetail(BtNodeResult::Succeeded));
    // 단일 실행 끝의 StopTree는 마지막 task에서 뿌리까지 다시 비활성 알림(Aborted)을 보낸다(UE
    // OnTreeFinished가 활성 노드를 남긴 채 StopTree를 부른다).
    CHECK(scene.events.LastDetail("X", ai_fixture::TestEventKind::Deactivation) ==
          ResultDetail(BtNodeResult::Aborted));
}

// 4.13절: InProgress task는 notifyTick이면 매 Tick 받고 FinishLatentTask 뒤 다음 Tick에 이어
// 탐색한다(notifyTaskFinished는 결과를 받는다). tick 간격 task는 남은 시간이 지나야 Tick한다.
TEST(BehaviorTreeRun_LatentTask) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(sequence) [W(latent), N]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(
        root, MakeTask(scene, tree, "W",
                       ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "N", ai_fixture::TestNotifyTaskFinished)));
    scene.control.For("W").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    // Slow(selector) [I(latent, tick 간격 0.1초)]
    const ObjectHandle slowTree = scene.Tree(2);
    const ObjectHandle slow = scene.Node<BtSelector>(slowTree, "Slow");
    REQUIRE(scene.SetRoot(slowTree, slow));
    const ObjectHandle interval = MakeTask(scene, slowTree, "I", ai_fixture::TestNotifyTick);
    scene.Get<ai_fixture::TestTask>(interval)->tickIntervals = true;
    REQUIRE(scene.AddChild(slow, interval));
    scene.control.For("I").result = BtNodeResult::InProgress;
    scene.control.For("I").tickInterval = 0.1f;
    auto slowBuilt = scene.Build(slowTree);
    REQUIRE(slowBuilt);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value(), BtExecutionMode::SingleRun));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "W! Wt", __LINE__);
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "W! Wt Wt", __LINE__);
    scene.control.For("W").finishOnTick = true;
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "W! Wt Wt Wt Wf", __LINE__);
    CHECK(scene.events.LastDetail("W", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Succeeded));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "W! Wt Wt Wt Wf N! Nf", __LINE__);
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(brain); }));

    // 0.1초(6 frame) 간격이면 1초 동안 처음 Tick과 열 번 남짓 Tick한다.
    scene.events.Clear();
    const ObjectHandle spaced = world.SpawnBrain();
    REQUIRE(world.StartTree(spaced, slowBuilt.Value()));
    world.Frames(61);
    const usize ticks = scene.events.CountOf("I", ai_fixture::TestEventKind::TickTask);
    CHECK(ticks >= 9 && ticks <= 12);
    const int32 last = scene.events.LastDetail("I", ai_fixture::TestEventKind::TickTask);
    CHECK(last >= 100 - FrameSlackMs && last <= 100 + FrameSlackMs);
}

// 4.13절: RestartTree(ForceReevaluateRootNode)는 활성 task를 중단하고 다시 고른다. StopTree(Safe)는
// latent 중단(InProgress)을 기다리고 FinishLatentAbort 뒤 다음 Tick에 멈춘다. 탐색 중 latent 중단은
// 끝난 뒤 미룬 실행을 잇는다. StopTree(Forced)는 기다리지 않는다(Warning).
TEST(BehaviorTreeRun_AbortAndLatentAbort) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // 트리마다 Root(selector) [latent task 하나]
    const char* const names[] = {"L", "S", "F", "G"};
    SharedPtr<const BehaviorTreeTemplateSet> sets[4];
    for (uint64 index = 0; index < 4; ++index) {
        const ObjectHandle tree = scene.Tree(index + 1);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.AddChild(
            root, MakeTask(scene, tree, names[index],
                           ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished)));
        scene.control.For(names[index]).result = BtNodeResult::InProgress;
        auto built = scene.Build(tree);
        REQUIRE(built);
        sets[index] = Move(built.Value());
    }

    scene.control.For("S").abortResult = BtNodeResult::InProgress;
    scene.control.For("F").abortResult = BtNodeResult::InProgress;
    scene.control.For("G").abortResult = BtNodeResult::InProgress;

    BtWorld world;
    REQUIRE(world.Start());

    // 뿌리 다시 평가: 중단 뒤 같은 task를 다시 실행한다.
    const ObjectHandle restart = world.SpawnBrain();
    REQUIRE(world.StartTree(restart, sets[0]));
    world.Frames(1);
    world.RestartTree(restart);
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "L! Lx Lf L!", __LINE__);
    CHECK(scene.events.LastDetail("L", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Aborted));
    world.StopTree(restart, BtStopMode::Forced);

    // Safe 정지는 latent 중단을 기다린다.
    scene.events.Clear();
    const ObjectHandle safe = world.SpawnBrain();
    REQUIRE(world.StartTree(safe, sets[1]));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "S! St", __LINE__);
    world.StopTree(safe);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "S! St Sx", __LINE__);
    CHECK(world.Started(safe));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "S! St Sx St", __LINE__);
    CHECK(world.Started(safe));
    scene.control.For("S").finishAbortOnTick = true;
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "S! St Sx St St Sf", __LINE__);
    CHECK(scene.events.LastDetail("S", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Aborted));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(safe); }, 2));
    CHECK(!world.Ticking(safe));

    // Forced 정지는 기다리지 않는다.
    scene.events.Clear();
    const ObjectHandle forced = world.SpawnBrain();
    REQUIRE(world.StartTree(forced, sets[2]));
    world.Frames(1);
    world.StopTree(forced, BtStopMode::Forced);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "F! Fx", __LINE__);
    CHECK(!world.Started(forced));
    CHECK(logs.Count(LogLevel::Warning, ForcedStopTemplate) == 1);

    // 탐색이 고른 task의 latent 중단이 끝나면 미룬 실행을 잇는다.
    scene.events.Clear();
    const ObjectHandle research = world.SpawnBrain();
    REQUIRE(world.StartTree(research, sets[3]));
    world.Frames(1);
    world.RestartTree(research);
    world.Frames(2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "G! Gx", __LINE__);
    scene.control.For("G").finishAbortOnTick = true;
    CHECK(world.RunUntil(
        [&]() noexcept {
            return scene.events.CountOf("G", ai_fixture::TestEventKind::Execute) == 2;
        },
        3));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "G! Gx Gf G!", __LINE__);
    CHECK(world.Started(research));
}

// 4.13절: service는 composite 활성에서 OnSearchStart, 적용에서 BecomeRelevant(task service는 실행
// 때)를 받는다. 간격·편차는 seed가 같으면 같다. callTickOnSearchStart는 활성 때 바로 Tick하고
// restartTimerOnEachActivation은 활성마다 다시 잰다. 반복 실행의 뿌리 service는 빠지지 않는다. Self
// decorator는 가지 안에서, LowerPriority는 실패한 뒤 활성 목록에 있고, applyDecoratorScope는
// composite를 떠날 때 범위 안 보조 노드를 뺀다.
TEST(BehaviorTreeRun_AuxiliaryNodes) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector, RS) [Seq(sequence, SS) [T(latent, TS)]]
    const ObjectHandle orderTree = scene.Tree(1);
    const ObjectHandle orderRoot = scene.Node<BtSelector>(orderTree, "Root");
    const ObjectHandle orderSeq = scene.Node<BtSequence>(orderTree, "Seq");
    const ObjectHandle orderTask = MakeTask(scene, orderTree, "T");
    REQUIRE(scene.SetRoot(orderTree, orderRoot));
    REQUIRE(scene.AddService<BtCompositeNode>(
        orderRoot, MakeService(scene, orderTree, "RS", 0.5f, 0.0f, RelevantNotify)));
    REQUIRE(scene.AddService<BtCompositeNode>(
        orderSeq, MakeService(scene, orderTree, "SS", 0.5f, 0.0f, RelevantNotify)));
    REQUIRE(scene.AddService<BtTaskNode>(
        orderTask, MakeService(scene, orderTree, "TS", 0.5f, 0.0f, RelevantNotify)));
    REQUIRE(scene.AddChild(orderRoot, orderSeq));
    REQUIRE(scene.AddChild(orderSeq, orderTask));
    scene.control.For("T").result = BtNodeResult::InProgress;
    auto orderBuilt = scene.Build(orderTree);
    REQUIRE(orderBuilt);

    // Jitter(selector, V 0.2±0.1초) [J(latent)]
    const ObjectHandle jitterTree = scene.Tree(2);
    const ObjectHandle jitter = scene.Node<BtSelector>(jitterTree, "Jitter");
    REQUIRE(scene.SetRoot(jitterTree, jitter));
    REQUIRE(
        scene.AddService<BtCompositeNode>(jitter, MakeService(scene, jitterTree, "V", 0.2f, 0.1f)));
    REQUIRE(scene.AddChild(jitter, MakeTask(scene, jitterTree, "J")));
    scene.control.For("J").result = BtNodeResult::InProgress;
    auto jitterBuilt = scene.Build(jitterTree);
    REQUIRE(jitterBuilt);

    // Timer(selector, RS2) [Cycle(sequence, CS 탐색 Tick, RT 다시 잼, NR) [Q]]
    const ObjectHandle timerTree = scene.Tree(3);
    const ObjectHandle timer = scene.Node<BtSelector>(timerTree, "Timer");
    const ObjectHandle cycle = scene.Node<BtSequence>(timerTree, "Cycle");
    REQUIRE(scene.SetRoot(timerTree, timer));
    REQUIRE(scene.AddService<BtCompositeNode>(
        timer, MakeService(scene, timerTree, "RS2", 0.5f, 0.0f, RelevantNotify)));
    const ObjectHandle onSearch = MakeService(scene, timerTree, "CS", 0.5f, 0.0f);
    scene.Get<ai_fixture::TestService>(onSearch)->callTickOnSearchStart = true;
    const ObjectHandle restartTimer = MakeService(scene, timerTree, "RT", 0.1f, 0.0f);
    scene.Get<ai_fixture::TestService>(restartTimer)->restartTimerOnEachActivation = true;
    REQUIRE(scene.AddService<BtCompositeNode>(cycle, onSearch));
    REQUIRE(scene.AddService<BtCompositeNode>(cycle, restartTimer));
    REQUIRE(
        scene.AddService<BtCompositeNode>(cycle, MakeService(scene, timerTree, "NR", 0.1f, 0.0f)));
    REQUIRE(scene.AddChild(timer, cycle));
    REQUIRE(scene.AddChild(cycle, MakeTask(scene, timerTree, "Q")));
    auto timerBuilt = scene.Build(timerTree);
    REQUIRE(timerBuilt);

    // Watch(selector) [A(Lo LowerPriority 거짓), B(So Self, latent)]
    const ObjectHandle watchTree = scene.Tree(4);
    const ObjectHandle watch = scene.Node<BtSelector>(watchTree, "Watch");
    REQUIRE(scene.SetRoot(watchTree, watch));
    const ObjectHandle watchA = MakeTask(scene, watchTree, "A");
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        watchA,
        MakeDecorator(scene, watchTree, "Lo", BtFlowAbortMode::LowerPriority, RelevantNotify)));
    const ObjectHandle watchB = MakeTask(scene, watchTree, "B", ai_fixture::TestNotifyTick);
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        watchB, MakeDecorator(scene, watchTree, "So", BtFlowAbortMode::Self, RelevantNotify)));
    REQUIRE(scene.AddChild(watch, watchA));
    REQUIRE(scene.AddChild(watch, watchB));
    scene.control.For("Lo").condition = false;
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto watchBuilt = scene.Build(watchTree);
    REQUIRE(watchBuilt);

    // Scope(sequence) [Inner(selector, 범위 적용) [A2(Lo2 LowerPriority 거짓), B2], C2(latent)]와
    // 범위 적용 없는 같은 모양(Lo3·B3·C3)
    SharedPtr<const BehaviorTreeTemplateSet> scopeSets[2];
    const char* const scopeSuffix[] = {"2", "3"};
    for (usize index = 0; index < 2; ++index) {
        char lo[4] = {'L', 'o', scopeSuffix[index][0], 0};
        char a2[3] = {'A', scopeSuffix[index][0], 0};
        char b2[3] = {'B', scopeSuffix[index][0], 0};
        char c2[3] = {'C', scopeSuffix[index][0], 0};
        const ObjectHandle tree = scene.Tree(10 + index);
        const ObjectHandle outer = scene.Node<BtSequence>(tree, "Outer");
        const ObjectHandle inner = scene.Node<BtSelector>(tree, "Inner");
        scene.Get<BtSelector>(inner)->applyDecoratorScope = index == 0;
        REQUIRE(scene.SetRoot(tree, outer));
        const ObjectHandle guarded = MakeTask(scene, tree, a2);
        REQUIRE(scene.AddDecorator<BtTaskNode>(
            guarded,
            MakeDecorator(scene, tree, lo, BtFlowAbortMode::LowerPriority, RelevantNotify)));
        REQUIRE(scene.AddChild(outer, inner));
        REQUIRE(scene.AddChild(inner, guarded));
        REQUIRE(scene.AddChild(inner, MakeTask(scene, tree, b2)));
        REQUIRE(scene.AddChild(outer, MakeTask(scene, tree, c2)));
        scene.control.For(lo).condition = false;
        scene.control.For(c2).result = BtNodeResult::InProgress;
        auto built = scene.Build(tree);
        REQUIRE(built);
        scopeSets[index] = Move(built.Value());
    }

    BtWorld world;
    REQUIRE(world.Start());

    // 활성 순서: 뿌리 service는 push 때 켜고, 탐색은 composite service의 OnSearchStart, 적용의
    // BecomeRelevant, task 실행의 task service 켜기·Tick 순서다. 정지는 활성 순서대로 끈다.
    const ObjectHandle order = world.SpawnBrain();
    REQUIRE(world.StartTree(order, orderBuilt.Value()));
    ExpectTrace(scene.events, AuxiliaryBits, "RSs RS+", __LINE__);
    world.Frames(1);
    ExpectTrace(scene.events, AuxiliaryBits | ExecuteBit, "RSs RS+ RSs SSs SS+ TS+ TS~ T!",
                __LINE__);
    CHECK(world.AuxActive(order, "RS") && world.AuxActive(order, "SS") &&
          world.AuxActive(order, "TS"));
    world.StopTree(order);
    ExpectTrace(scene.events, AuxiliaryBits | ExecuteBit | AbortBit,
                "RSs RS+ RSs SSs SS+ TS+ TS~ T! RS- SS- TS- Tx", __LINE__);

    // 간격·편차: 같은 seed면 같은 간격이고 모두 [0.1, 0.3]초(+ 한 frame) 안이다.
    TickTimes runs[3];
    const uint64 seeds[] = {FirstSeed, FirstSeed, OtherSeed};
    for (usize index = 0; index < 3; ++index) {
        scene.events.Clear();
        const ObjectHandle brain = world.SpawnBrain();
        const uint64 seed = seeds[index];
        REQUIRE(world.On(
            brain, [seed](BehaviorTreeComponent& value) noexcept { value.SetRandomSeed(seed); }));
        REQUIRE(world.StartTree(brain, jitterBuilt.Value()));
        world.Frames(120);
        world.StopTree(brain);
        runs[index] = CollectTickTimes(scene.events, "V");
    }

    CHECK(runs[0].count >= 6);
    CHECK(runs[0] == runs[1]);
    CHECK(!(runs[0] == runs[2]));
    for (usize index = 0; index < runs[0].count; ++index) {
        CHECK(runs[0].values[index] >= 100 - FrameSlackMs &&
              runs[0].values[index] <= 300 + FrameSlackMs);
    }

    // callTickOnSearchStart·restartTimerOnEachActivation·반복 뿌리 service.
    scene.events.Clear();
    const ObjectHandle timed = world.SpawnBrain();
    REQUIRE(world.StartTree(timed, timerBuilt.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, SearchBit | TickNodeBit, "RS2s RS2s CSs CS~ RTs NRs", __LINE__);
    CHECK(scene.events.LastDetail("CS", ai_fixture::TestEventKind::TickNode) == 0);
    world.Frames(60);
    CHECK(scene.events.CountOf("RT", ai_fixture::TestEventKind::TickNode) == 0);
    CHECK(scene.events.CountOf("NR", ai_fixture::TestEventKind::TickNode) >= 3);
    CHECK(scene.events.CountOf("Q", ai_fixture::TestEventKind::Execute) >= 10);
    CHECK(scene.events.CountOf("RS2", ai_fixture::TestEventKind::BecomeRelevant) == 1);
    CHECK(scene.events.CountOf("RS2", ai_fixture::TestEventKind::CeaseRelevant) == 0);
    world.StopTree(timed);
    CHECK(scene.events.CountOf("RS2", ai_fixture::TestEventKind::CeaseRelevant) == 1);

    // 단일 실행은 끝날 때 뿌리 service를 뺀다.
    scene.events.Clear();
    const ObjectHandle once = world.SpawnBrain();
    REQUIRE(world.StartTree(once, timerBuilt.Value(), BtExecutionMode::SingleRun));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(once); }));
    ExpectTrace(scene.events, BecomeBit | CeaseBit, "RS2+ RS2-", __LINE__);

    // 관찰 decorator: LowerPriority는 실패한 뒤, Self는 가지 안에서 활성 목록에 있다.
    scene.events.Clear();
    const ObjectHandle watcher = world.SpawnBrain();
    REQUIRE(world.StartTree(watcher, watchBuilt.Value(), BtExecutionMode::SingleRun));
    world.Frames(1);
    ExpectTrace(scene.events, BecomeBit | CeaseBit | ExecuteBit, "Lo+ So+ B!", __LINE__);
    CHECK(world.AuxActive(watcher, "Lo") && world.AuxActive(watcher, "So"));
    scene.control.For("B").finishOnTick = true;
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(watcher); }));
    ExpectTrace(scene.events, BecomeBit | CeaseBit | ExecuteBit, "Lo+ So+ B! So- Lo-", __LINE__);

    // applyDecoratorScope: 범위를 떠나면 안의 LowerPriority decorator를 뺀다.
    scene.events.Clear();
    const ObjectHandle scoped = world.SpawnBrain();
    REQUIRE(world.StartTree(scoped, scopeSets[0]));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("C2", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, BecomeBit | CeaseBit | ExecuteBit, "Lo2+ B2! Lo2- C2!", __LINE__);
    CHECK(!world.AuxActive(scoped, "Lo2"));

    scene.events.Clear();
    const ObjectHandle unscoped = world.SpawnBrain();
    REQUIRE(world.StartTree(unscoped, scopeSets[1]));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("C3", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, BecomeBit | CeaseBit | ExecuteBit, "Lo3+ B3! C3!", __LINE__);
    CHECK(world.AuxActive(unscoped, "Lo3"));
}

// 4.13절: node memory는 UE InitializeNodeHelper 순서로 초기화하고 정지 때 같은 순서로 정리한다
// (Destroy). 버린 탐색(IgnoreRestartSelf·searchEnd 밖)은 탐색 중 바뀐 memory를 되돌린다.
// LowerPriority 관찰자의 요청은 낮은 우선순위 task를 중단한다. 실행 노드는 새지 않는다.
TEST(BehaviorTreeRun_NodeMemory) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // R(TestComposite, RS) [T(D, TS)]
    const ObjectHandle orderTree = scene.Tree(1);
    const ObjectHandle composite = scene.Node<ai_fixture::TestComposite>(orderTree, "R");
    SetMemory(scene, composite, 4);
    REQUIRE(scene.SetRoot(orderTree, composite));
    REQUIRE(scene.AddService<BtCompositeNode>(composite,
                                              MakeService(scene, orderTree, "RS", 0.5f, 0.0f)));
    const ObjectHandle orderTask = MakeTask(scene, orderTree, "T");
    SetMemory(scene, orderTask, 4);
    REQUIRE(scene.AddDecorator<BtTaskNode>(orderTask, MakeDecorator(scene, orderTree, "D")));
    REQUIRE(
        scene.AddService<BtTaskNode>(orderTask, MakeService(scene, orderTree, "TS", 0.5f, 0.0f)));
    REQUIRE(scene.AddChild(composite, orderTask));
    scene.control.For("T").result = BtNodeResult::InProgress;
    auto orderBuilt = scene.Build(orderTree);
    REQUIRE(orderBuilt);

    // Self(selector) [T2(G memory 조건 수, IgnoreRestartSelf, latent)]
    const ObjectHandle selfTree = scene.Tree(2);
    const ObjectHandle selfRoot = scene.Node<BtSelector>(selfTree, "R2");
    REQUIRE(scene.SetRoot(selfTree, selfRoot));
    const ObjectHandle selfTask = MakeTask(scene, selfTree, "T2", ai_fixture::TestNotifyTick);
    scene.Get<ai_fixture::TestTask>(selfTask)->ignoreRestartSelf = true;
    const ObjectHandle guard = MakeDecorator(scene, selfTree, "G");
    SetMemory(scene, guard, 4);
    REQUIRE(scene.AddDecorator<BtTaskNode>(selfTask, guard));
    REQUIRE(scene.AddChild(selfRoot, selfTask));
    scene.control.For("T2").result = BtNodeResult::InProgress;
    auto selfBuilt = scene.Build(selfTree);
    REQUIRE(selfBuilt);

    // Range(selector) [A3(H LowerPriority memory 조건 수, 거짓), B3(latent)]
    const ObjectHandle rangeTree = scene.Tree(3);
    const ObjectHandle rangeRoot = scene.Node<BtSelector>(rangeTree, "R3");
    REQUIRE(scene.SetRoot(rangeTree, rangeRoot));
    const ObjectHandle rangeA = MakeTask(scene, rangeTree, "A3");
    const ObjectHandle observer =
        MakeDecorator(scene, rangeTree, "H", BtFlowAbortMode::LowerPriority);
    SetMemory(scene, observer, 4);
    REQUIRE(scene.AddDecorator<BtTaskNode>(rangeA, observer));
    REQUIRE(scene.AddChild(rangeRoot, rangeA));
    REQUIRE(scene.AddChild(rangeRoot, MakeTask(scene, rangeTree, "B3")));
    scene.control.For("H").condition = false;
    scene.control.For("A3").result = BtNodeResult::InProgress;
    scene.control.For("B3").result = BtNodeResult::InProgress;
    auto rangeBuilt = scene.Build(rangeTree);
    REQUIRE(rangeBuilt);

    {
        BtWorld world;
        REQUIRE(world.Start());

        const ObjectHandle order = world.SpawnBrain();
        REQUIRE(world.StartTree(order, orderBuilt.Value()));
        ExpectTrace(scene.events, ai_fixture::TestEventMemory, "RSi Ri Di TSi Ti", __LINE__);
        CHECK(scene.events.LastDetail("T", ai_fixture::TestEventKind::InitializeMemory) ==
              static_cast<int32>(BtMemoryInit::Initialize));
        world.Frames(1);
        CHECK(world.Counter(order, "T") == 1);
        world.StopTree(order);
        ExpectTrace(scene.events, ai_fixture::TestEventMemory, "RSi Ri Di TSi Ti RSc Rc Dc TSc Tc",
                    __LINE__);
        CHECK(scene.events.LastDetail("T", ai_fixture::TestEventKind::CleanupMemory) ==
              static_cast<int32>(BtMemoryClear::Destroy));

        // IgnoreRestartSelf: 같은 task를 다시 고른 탐색은 버리고 G의 조건 수를 되돌린다.
        scene.events.Clear();
        const ObjectHandle self = world.SpawnBrain();
        REQUIRE(world.StartTree(self, selfBuilt.Value(), BtExecutionMode::SingleRun));
        world.Frames(1);
        CHECK(world.Counter(self, "G") == 1);
        world.RestartTree(self);
        world.Frames(1);
        CHECK(scene.events.CountOf("G", ai_fixture::TestEventKind::Condition) == 2);
        CHECK(world.Counter(self, "G") == 1);
        ExpectTrace(scene.events, ExecuteBit | AbortBit, "T2!", __LINE__);
        scene.control.For("T2").finishOnTick = true;
        CHECK(world.RunUntil([&]() noexcept { return !world.Started(self); }));
        ExpectTrace(scene.events, ExecuteBit | AbortBit, "T2!", __LINE__);

        // searchEnd: 요청 뒤 조건이 다시 거짓이면 범위 밖 task를 찾은 탐색을 버린다.
        scene.events.Clear();
        const ObjectHandle range = world.SpawnBrain();
        REQUIRE(world.StartTree(range, rangeBuilt.Value()));
        world.Frames(1);
        ExpectTrace(scene.events, ConditionBit | ExecuteBit, "H? B3!", __LINE__);
        CHECK(world.AuxActive(range, "H"));
        auto request = [&]() noexcept {
            CHECK(world.On(range, [](BehaviorTreeComponent& value) noexcept {
                const BehaviorTreeTemplate& tree = *value.RootTemplate();
                const auto* root =
                    static_cast<const BtRuntimeComposite*>(FindRuntimeNode(tree, "R3"));
                const BtRuntimeNode* decorator = FindRuntimeNode(tree, "H");
                value.RequestExecution(*root, 0, *decorator, 0, BtNodeResult::Aborted);
            }));
        };

        scene.control.For("H").condition = true;
        request();
        CHECK(world.Counter(range, "H") == 2);
        scene.control.For("H").condition = false;
        world.Frames(1);
        CHECK(scene.events.CountOf("H", ai_fixture::TestEventKind::Condition) == 3);
        CHECK(world.Counter(range, "H") == 2);
        ExpectTrace(scene.events, ExecuteBit | AbortBit, "B3!", __LINE__);

        // 조건이 참이면 높은 우선순위 가지로 바꾼다(B3 중단 뒤 A3).
        scene.control.For("H").condition = true;
        request();
        world.Frames(1);
        ExpectTrace(scene.events, ExecuteBit | AbortBit, "B3! B3x A3!", __LINE__);
    }

    // 엔진이 닫히면 component가 template 묶음을 놓는다.
    orderBuilt.Value().Reset();
    selfBuilt.Value().Reset();
    rangeBuilt.Value().Reset();
    CHECK(scene.live == 0);
}

// 4.13절: null 묶음·맞지 않는 blackboard는 InvalidArgument와 Error 로그다(뿌리 없는 요청 트리는
// 만들기가 거절한다 — 실행할 수 없는 하위 template은 AI2d). 같은 트리를 다시 시작하면 할 일이 없고,
// 다른 트리는 Info 로그 뒤 정리하고 바꾼다.
TEST(BehaviorTreeRun_StartStopErrors) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle flagBoard = scene.Board(1);
    REQUIRE(scene.AddKey(flagBoard, "Flag", BlackboardKeyKind::Bool));
    const ObjectHandle countBoard = scene.Board(2);
    REQUIRE(scene.AddKey(countBoard, "Count", BlackboardKeyKind::Int));

    // 트리마다 Root(selector) [latent task 하나]: Z(Flag 판), Y(Count 판), W(Count 판)
    const char* const names[] = {"Z", "Y", "W"};
    const ObjectHandle boards[] = {flagBoard, countBoard, countBoard};
    SharedPtr<const BehaviorTreeTemplateSet> sets[3];
    for (uint64 index = 0; index < 3; ++index) {
        const ObjectHandle tree = scene.Tree(index + 2);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.SetBoard(tree, boards[index]));
        REQUIRE(scene.AddChild(root, MakeTask(scene, tree, names[index])));
        scene.control.For(names[index]).result = BtNodeResult::InProgress;
        auto built = scene.Build(tree);
        REQUIRE(built);
        sets[index] = Move(built.Value());
    }

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain(true);
    REQUIRE(!brain.IsNull());
    auto actor = world.Current().With<BehaviorTreeComponent>(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
    REQUIRE(actor);
    const ObjectHandle blackboard =
        world.Current().FindComponent<BlackboardComponent>(actor.Value());
    REQUIRE(!blackboard.IsNull());
    REQUIRE(world.Current().With<BlackboardComponent>(
        blackboard, [&](BlackboardComponent& value) noexcept {
            return value.InitializeBlackboard(sets[1]->Template(0)->Blackboard());
        }));

    auto none = world.StartTree(brain, SharedPtr<const BehaviorTreeTemplateSet>());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, StartFailedTemplate) == 1);

    auto incompatible = world.StartTree(brain, sets[0]);
    CHECK(!incompatible && incompatible.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, IncompatibleTemplate) == 1);
    CHECK(!world.Started(brain));
    CHECK(scene.events.CountOf(ai_fixture::TestEventKind::InitializeMemory) == 0);

    REQUIRE(world.StartTree(brain, sets[1]));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventMemory | ExecuteBit, "Yi Y!", __LINE__);

    // 같은 트리는 할 일이 없다.
    REQUIRE(world.StartTree(brain, sets[1]));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventMemory | ExecuteBit, "Yi Y!", __LINE__);
    CHECK(logs.Count(LogLevel::Info, ReplacedTemplate) == 0);

    // 다른 트리는 멈추고(중단·정리) 바꾼다.
    REQUIRE(world.StartTree(brain, sets[2]));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventMemory | ExecuteBit | AbortBit,
                "Yi Y! Yx Yc Wi W!", __LINE__);
    CHECK(logs.Count(LogLevel::Info, ReplacedTemplate) == 1);
    CHECK(world.Started(brain));
}

// 4.13절: 할 일이 없으면 Tick이 꺼지고, 시작·요청은 Tick을 켜 다음 Tick에 탐색하며, 활성 service가
// 있으면 그 남은 시간을 Tick 간격으로 둔다.
TEST(BehaviorTreeRun_TickSchedule) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Idle(selector) [K(latent, Tick 없음)]
    const ObjectHandle idleTree = scene.Tree(1);
    const ObjectHandle idle = scene.Node<BtSelector>(idleTree, "Idle");
    REQUIRE(scene.SetRoot(idleTree, idle));
    REQUIRE(scene.AddChild(idle, MakeTask(scene, idleTree, "K")));
    scene.control.For("K").result = BtNodeResult::InProgress;
    auto idleBuilt = scene.Build(idleTree);
    REQUIRE(idleBuilt);

    // Timed(selector, S 0.5초) [L(latent)]
    const ObjectHandle timedTree = scene.Tree(2);
    const ObjectHandle timed = scene.Node<BtSelector>(timedTree, "Timed");
    REQUIRE(scene.SetRoot(timedTree, timed));
    REQUIRE(
        scene.AddService<BtCompositeNode>(timed, MakeService(scene, timedTree, "S", 0.5f, 0.0f)));
    REQUIRE(scene.AddChild(timed, MakeTask(scene, timedTree, "L")));
    scene.control.For("L").result = BtNodeResult::InProgress;
    auto timedBuilt = scene.Build(timedTree);
    REQUIRE(timedBuilt);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    CHECK(!world.Ticking(brain));
    REQUIRE(world.StartTree(brain, idleBuilt.Value()));
    CHECK(world.Ticking(brain));
    CHECK(scene.events.CountOf(ai_fixture::TestEventKind::Execute) == 0);
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit, "K!", __LINE__);
    CHECK(world.Started(brain));
    CHECK(!world.Ticking(brain));

    // 요청은 Tick을 켜고 다음 Tick에 탐색한다.
    world.RestartTree(brain);
    CHECK(world.Ticking(brain));
    ExpectTrace(scene.events, ExecuteBit, "K!", __LINE__);
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit, "K! K!", __LINE__);
    CHECK(!world.Ticking(brain));

    // service 남은 시간이 Tick 간격이다.
    const ObjectHandle serviced = world.SpawnBrain();
    REQUIRE(world.StartTree(serviced, timedBuilt.Value()));
    world.Frames(1);
    CHECK(world.Ticking(serviced));
    auto interval = world.On(serviced, [](BehaviorTreeComponent& value) noexcept {
        return value.GetTickSettings().intervalSeconds;
    });
    REQUIRE(interval);
    CHECK(interval.Value() > 0.5 - 2.0 * FrameSeconds && interval.Value() <= 0.5);
    world.Frames(60);
    const usize ticks = scene.events.CountOf("S", ai_fixture::TestEventKind::TickNode);
    CHECK(ticks >= 1 && ticks <= 2);
}

// 4.13절: task 실행 중 StopTree·RequestExecution(결과)는 미뤘다가 ExecuteTask가 활성 task를 둔 뒤
// 처리한다(StopTree는 그 task를 중단하고, Failed 요청은 다음 자식으로 간다).
TEST(BehaviorTreeRun_BranchActionsDeferred) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Stop(selector) [S(실행 중 StopTree)]
    const ObjectHandle stopTree = scene.Tree(1);
    const ObjectHandle stop = scene.Node<BtSelector>(stopTree, "Stop");
    REQUIRE(scene.SetRoot(stopTree, stop));
    REQUIRE(scene.AddChild(stop, MakeTask(scene, stopTree, "S")));
    scene.control.For("S").result = BtNodeResult::InProgress;
    scene.control.For("S").stopOnExecute = true;
    auto stopBuilt = scene.Build(stopTree);
    REQUIRE(stopBuilt);

    // Ask(selector) [R(실행 중 RequestExecution(Failed)), F]
    const ObjectHandle askTree = scene.Tree(2);
    const ObjectHandle ask = scene.Node<BtSelector>(askTree, "Ask");
    REQUIRE(scene.SetRoot(askTree, ask));
    REQUIRE(scene.AddChild(ask, MakeTask(scene, askTree, "R")));
    REQUIRE(scene.AddChild(ask, MakeTask(scene, askTree, "F")));
    scene.control.For("R").result = BtNodeResult::InProgress;
    scene.control.For("R").requestOnExecute = true;
    scene.control.For("F").result = BtNodeResult::InProgress;
    auto askBuilt = scene.Build(askTree);
    REQUIRE(askBuilt);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle stopper = world.SpawnBrain();
    REQUIRE(world.StartTree(stopper, stopBuilt.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "S! Sx", __LINE__);
    CHECK(!world.Started(stopper));

    scene.events.Clear();
    const ObjectHandle asker = world.SpawnBrain();
    REQUIRE(world.StartTree(asker, askBuilt.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "R!", __LINE__);
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "R! Rx F!", __LINE__);
    CHECK(world.Started(asker));
}

// 4.13절: 메시지는 brain·AiController·Pawn(그 Controller의 brain)으로 가고, 관찰자는 이름과 id로
// 거르며 처리 중 해제하면 그 뒤로 부르지 않는다. task의 WaitForMessage는 기본 OnMessage로 끝나고
// (Active면 결과, Aborting이면 중단 끝), 다른 이름·id는 무시한다.
TEST(AiMessage_ObserversAndBehaviorTree) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Wait(selector) [M(메시지 대기)]·Hold(selector) [H(메시지 대기, 중단도 메시지로 끝)]
    const char* const names[] = {"M", "H"};
    SharedPtr<const BehaviorTreeTemplateSet> sets[2];
    for (uint64 index = 0; index < 2; ++index) {
        const ObjectHandle tree = scene.Tree(index + 1);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.AddChild(
            root, MakeTask(scene, tree, names[index], ai_fixture::TestNotifyTaskFinished)));
        auto built = scene.Build(tree);
        REQUIRE(built);
        sets[index] = Move(built.Value());
    }

    BtWorld world;
    REQUIRE(world.Start());
    World& current = world.Current();
    auto controller = current.SpawnActor<AiController>();
    REQUIRE(controller);
    auto pawn = current.SpawnActor<Pawn>();
    REQUIRE(pawn);
    REQUIRE(current.With<Controller>(controller.Value(), [&](Controller& value) noexcept {
        return value.Possess(pawn.Value());
    }));
    const ObjectHandle brain = world.AddBrain(controller.Value());
    REQUIRE(!brain.IsNull());

    const Name ping = world.Intern("Ping");
    const Name other = world.Intern("Other");
    const Name done = world.Intern("Done");
    REQUIRE(!ping.IsNone() && !other.IsNone() && !done.IsNone());

    // 이름만·id 5 관찰자와, 처음 불릴 때 뒤 관찰자를 푸는 관찰자다.
    int32 any = 0;
    int32 filtered = 0;
    int32 late = 0;
    AiMessageObserverHandle lateHandle = InvalidAiMessageObserverHandle;
    REQUIRE(world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        auto first = value.RegisterMessageObserver(
            ping, AiRequestId::Invalid(),
            AiMessageObserver::CreateLambda(
                [&](BrainComponent&, const AiMessage&) noexcept { ++any; }));
        auto second = value.RegisterMessageObserver(
            ping, AiRequestId::FromValue(5),
            AiMessageObserver::CreateLambda(
                [&](BrainComponent&, const AiMessage&) noexcept { ++filtered; }));
        auto remover = value.RegisterMessageObserver(
            other, AiRequestId::Invalid(),
            AiMessageObserver::CreateLambda([&](BrainComponent& owner, const AiMessage&) noexcept {
                owner.UnregisterMessageObserver(lateHandle);
            }));
        auto third = value.RegisterMessageObserver(
            other, AiRequestId::Invalid(),
            AiMessageObserver::CreateLambda(
                [&](BrainComponent&, const AiMessage&) noexcept { ++late; }));
        lateHandle = third ? third.Value() : InvalidAiMessageObserverHandle;
        return first && second && remover && third;
    }));

    // brain·Controller·Pawn으로 보낸다(다음 Tick에 처리).
    SendAiMessage(current, brain, AiMessage(ping, ObjectHandle{}, AiRequestId::FromValue(5)));
    CHECK(any == 0);
    world.Frames(1);
    CHECK(any == 1 && filtered == 1);
    SendAiMessage(current, controller.Value(),
                  AiMessage(ping, ObjectHandle{}, AiRequestId::FromValue(6)));
    SendAiMessage(current, pawn.Value(),
                  AiMessage(ping, ObjectHandle{}, AiRequestId::FromValue(5)));
    world.Frames(1);
    CHECK(any == 3 && filtered == 2);
    CHECK(!world.Ticking(brain));

    // 처리 중 해제한 관찰자는 부르지 않는다.
    SendAiMessage(current, brain, AiMessage(other, ObjectHandle{}));
    world.Frames(1);
    CHECK(late == 0);
    CHECK(any == 3);

    // task 대기: 다른 이름·id는 무시하고, 맞는 메시지는 결과로 끝낸다.
    scene.control.For("M").waitForMessage = true;
    scene.control.For("M").waitMessage = done;
    scene.control.For("M").waitRequestId = AiRequestId::FromValue(9);
    REQUIRE(world.StartTree(brain, sets[0], BtExecutionMode::SingleRun));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "M!", __LINE__);
    SendAiMessage(current, brain, AiMessage(ping, ObjectHandle{}, AiRequestId::FromValue(9)));
    SendAiMessage(current, brain, AiMessage(done, ObjectHandle{}, AiRequestId::FromValue(8)));
    world.Frames(2);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "M!", __LINE__);
    SendAiMessage(
        current, brain,
        AiMessage(done, ObjectHandle{}, AiRequestId::FromValue(9), AiMessageStatus::Failure));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "M! Mm Mf", __LINE__);
    CHECK(scene.events.LastDetail("M", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Failed));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(brain); }, 2));

    // 중단 중 메시지는 latent 중단을 끝낸다.
    scene.events.Clear();
    scene.control.For("H").waitForMessage = true;
    scene.control.For("H").waitMessage = done;
    scene.control.For("H").abortResult = BtNodeResult::InProgress;
    REQUIRE(world.StartTree(brain, sets[1]));
    world.Frames(1);
    world.StopTree(brain);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "H! Hx", __LINE__);
    CHECK(world.Started(brain));
    SendAiMessage(current, pawn.Value(), AiMessage(done, ObjectHandle{}));
    world.Frames(1);
    ExpectTrace(scene.events, ai_fixture::TestEventTask, "H! Hx Hm Hf", __LINE__);
    CHECK(scene.events.LastDetail("H", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Aborted));
    CHECK(world.RunUntil([&]() noexcept { return !world.Started(brain); }, 2));
}

// 5.8절: 실행 중 가지의 Self decorator 조건이 거짓이 되면 그 가지 task를 중단하고 다음 가지로
// 간다. 조건이 그대로 참이면(결과가 바뀌지 않았으면) 할 일이 없다.
TEST(BehaviorTreeRun_ObserverAbortSelf) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent, D Self), B(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle a = MakeTask(scene, tree, "A");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, a));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, tree, "D", BtFlowAbortMode::Self)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A!", __LINE__);
    CHECK(world.AuxActive(brain, "D"));

    // 조건이 참 그대로면 실행 중인 가지를 건드리지 않는다.
    CHECK(world.FlowAbort(brain, "D"));
    world.Frames(2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A!", __LINE__);

    // 거짓이 되면 A를 중단하고 B로 간다.
    scene.control.For("D").condition = false;
    CHECK(world.FlowAbort(brain, "D"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B!", __LINE__);
    CHECK(world.Status(brain, "B") == BtTaskStatus::Active);
    CHECK(logs.Count(LogLevel::Error, LowerPriorityRestartTemplate) == 0);
}

// 5.8절: 낮은 우선순위 task가 도는 중 앞 가지의 LowerPriority decorator 조건이 참이 되면 그 task를
// 중단하고 앞 가지를 실행한다. 실행 중이 아닌 가지의 decorator가 거짓이 되면 그 가지의 활성 보조
// 노드를 뺀다. latent 중단을 기다리는 동안 다시 거짓이 되면 부모의 모든 자식을 다시 본다.
TEST(BehaviorTreeRun_ObserverAbortLowerPriority) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent, D LowerPriority), B(latent)]
    const ObjectHandle enterTree = scene.Tree(1);
    const ObjectHandle enter = scene.Node<BtSelector>(enterTree, "Root");
    const ObjectHandle a = MakeTask(scene, enterTree, "A");
    REQUIRE(scene.SetRoot(enterTree, enter));
    REQUIRE(scene.AddChild(enter, a));
    REQUIRE(scene.AddChild(enter, MakeTask(scene, enterTree, "B")));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        a, MakeDecorator(scene, enterTree, "D", BtFlowAbortMode::LowerPriority)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    scene.control.For("D").condition = false;
    auto enterBuilt = scene.Build(enterTree);
    REQUIRE(enterBuilt);

    // Root(selector) [X(selector, D1 LowerPriority) [Y(D2 LowerPriority)], C(latent)]
    const ObjectHandle scopeTree = scene.Tree(2);
    const ObjectHandle scopeRoot = scene.Node<BtSelector>(scopeTree, "Root2");
    const ObjectHandle x = scene.Node<BtSelector>(scopeTree, "X");
    const ObjectHandle y = MakeTask(scene, scopeTree, "Y");
    REQUIRE(scene.SetRoot(scopeTree, scopeRoot));
    REQUIRE(scene.AddChild(scopeRoot, x));
    REQUIRE(scene.AddChild(x, y));
    REQUIRE(scene.AddChild(scopeRoot, MakeTask(scene, scopeTree, "C")));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(
        x, MakeDecorator(scene, scopeTree, "D1", BtFlowAbortMode::LowerPriority)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        y, MakeDecorator(scene, scopeTree, "D2", BtFlowAbortMode::LowerPriority)));
    scene.control.For("C").result = BtNodeResult::InProgress;
    scene.control.For("D2").condition = false;
    auto scopeBuilt = scene.Build(scopeTree);
    REQUIRE(scopeBuilt);

    // Root(selector) [P(latent, DP LowerPriority), Q(latent, latent 중단)]
    const ObjectHandle pendingTree = scene.Tree(3);
    const ObjectHandle pendingRoot = scene.Node<BtSelector>(pendingTree, "Root3");
    const ObjectHandle p = MakeTask(scene, pendingTree, "P");
    REQUIRE(scene.SetRoot(pendingTree, pendingRoot));
    REQUIRE(scene.AddChild(pendingRoot, p));
    REQUIRE(scene.AddChild(
        pendingRoot, MakeTask(scene, pendingTree, "Q",
                              ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        p, MakeDecorator(scene, pendingTree, "DP", BtFlowAbortMode::LowerPriority)));
    scene.control.For("P").result = BtNodeResult::InProgress;
    scene.control.For("Q").result = BtNodeResult::InProgress;
    scene.control.For("Q").abortResult = BtNodeResult::InProgress;
    scene.control.For("DP").condition = false;
    auto pendingBuilt = scene.Build(pendingTree);
    REQUIRE(pendingBuilt);

    BtWorld world;
    REQUIRE(world.Start());

    // 앞 가지로 들어간다.
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, enterBuilt.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "B!", __LINE__);
    CHECK(world.AuxActive(brain, "D"));
    scene.control.For("D").condition = true;
    CHECK(world.FlowAbort(brain, "D"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "B! Bx A!", __LINE__);
    world.StopTree(brain, BtStopMode::Forced);

    // 실행 중이 아닌 가지가 거짓이 되면 그 가지의 보조 노드를 뺀다.
    scene.events.Clear();
    const ObjectHandle scoped = world.SpawnBrain();
    REQUIRE(world.StartTree(scoped, scopeBuilt.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "C!", __LINE__);
    CHECK(world.AuxActive(scoped, "D1"));
    CHECK(world.AuxActive(scoped, "D2"));
    scene.control.For("D1").condition = false;
    CHECK(world.FlowAbort(scoped, "D1"));
    CHECK(world.AuxActive(scoped, "D1"));
    CHECK(!world.AuxActive(scoped, "D2"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "C!", __LINE__);
    world.StopTree(scoped, BtStopMode::Forced);

    // 중단 대기 중 다시 거짓이 되면 다시 탐색해 Q로 돌아간다(P를 실행하지 않는다).
    scene.events.Clear();
    const ObjectHandle pending = world.SpawnBrain();
    REQUIRE(world.StartTree(pending, pendingBuilt.Value()));
    world.Frames(1);
    scene.control.For("DP").condition = true;
    CHECK(world.FlowAbort(pending, "DP"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "Q! Qx", __LINE__);
    scene.control.For("DP").condition = false;
    CHECK(world.FlowAbort(pending, "DP"));
    scene.control.For("Q").finishAbortOnTick = true;
    CHECK(world.RunUntil(
        [&]() noexcept {
            return scene.events.CountOf("Q", ai_fixture::TestEventKind::Execute) == 2;
        },
        4));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "Q! Qx Qf Q!", __LINE__);
    CHECK(scene.events.CountOf("P", ai_fixture::TestEventKind::Execute) == 0);
}

// 5.8절: Both는 실행 중인 가지면 Self(떠나기), 아니면 LowerPriority(들어가기)로 움직인다.
// ConditionPassing은 조건이 통과하면 실행 중인 가지를 처음부터 다시 한다.
TEST(BehaviorTreeRun_ObserverAbortBoth) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent, D Both), B(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle a = MakeTask(scene, tree, "A");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, a));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(a, MakeDecorator(scene, tree, "D", BtFlowAbortMode::Both)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    world.Frames(1);

    // 실행 중: Self.
    scene.control.For("D").condition = false;
    CHECK(world.FlowAbort(brain, "D"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B!", __LINE__);

    // 실행 중이 아님: LowerPriority.
    scene.control.For("D").condition = true;
    CHECK(world.FlowAbort(brain, "D"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B! Bx A!", __LINE__);

    // ConditionResultChanged는 실행 중인 가지를 그대로 두고, ConditionPassing은 다시 한다.
    CHECK(world.FlowAbort(brain, "D"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B! Bx A!", __LINE__);
    CHECK(world.FlowAbort(brain, "D", BtDecoratorAbortRequest::ConditionPassing));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B! Bx A! Ax A!", __LINE__);
}

// 5.8절: branch action을 미루는 동안(탐색 적용의 OnBecomeRelevant) 온 요청은 대기열에 들어가 task
// 실행 뒤 처리된다 — 그때는 새 task가 실행 중인 가지다. Tick 중 요청은 바로 처리된다.
TEST(BehaviorTreeRun_ObserverAbortDeferred) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent, D Self — 활성 때 ConditionPassing 요청), B(latent)]
    const ObjectHandle deferTree = scene.Tree(1);
    const ObjectHandle deferRoot = scene.Node<BtSelector>(deferTree, "Root");
    const ObjectHandle a = MakeTask(scene, deferTree, "A");
    REQUIRE(scene.SetRoot(deferTree, deferRoot));
    REQUIRE(scene.AddChild(deferRoot, a));
    REQUIRE(scene.AddChild(deferRoot, MakeTask(scene, deferTree, "B")));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        a, MakeDecorator(scene, deferTree, "D", BtFlowAbortMode::Self, RelevantNotify)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    scene.control.For("D").flowAbortOnRelevant = true;
    scene.control.For("D").flowAbortRequest = BtDecoratorAbortRequest::ConditionPassing;
    auto deferBuilt = scene.Build(deferTree);
    REQUIRE(deferBuilt);

    // Root(selector) [H(latent, T LowerPriority — Tick마다 요청), L(latent)]
    const ObjectHandle tickTree = scene.Tree(2);
    const ObjectHandle tickRoot = scene.Node<BtSelector>(tickTree, "Root2");
    const ObjectHandle h = MakeTask(scene, tickTree, "H");
    REQUIRE(scene.SetRoot(tickTree, tickRoot));
    REQUIRE(scene.AddChild(tickRoot, h));
    REQUIRE(scene.AddChild(tickRoot, MakeTask(scene, tickTree, "L")));
    REQUIRE(scene.AddDecorator<BtTaskNode>(h, MakeDecorator(scene, tickTree, "T",
                                                            BtFlowAbortMode::LowerPriority,
                                                            ai_fixture::TestNotifyTick)));
    scene.control.For("H").result = BtNodeResult::InProgress;
    scene.control.For("L").result = BtNodeResult::InProgress;
    scene.control.For("T").condition = false;
    scene.control.For("T").flowAbortOnTick = true;
    auto tickBuilt = scene.Build(tickTree);
    REQUIRE(tickBuilt);

    BtWorld world;
    REQUIRE(world.Start());

    // 미룬 요청은 A 실행 뒤 처리돼 A를 처음부터 다시 한다(미루지 않으면 A가 아직 실행 중이 아니라
    // Self 평가가 A 가지를 떠난다).
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, deferBuilt.Value()));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A!", __LINE__);
    scene.control.For("D").flowAbortOnRelevant = false;
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax A!", __LINE__);
    world.Frames(2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax A!", __LINE__);
    CHECK(scene.events.CountOf("B", ai_fixture::TestEventKind::Execute) == 0);
    world.StopTree(brain, BtStopMode::Forced);

    // Tick 중 요청은 그 Tick에 처리된다.
    scene.events.Clear();
    const ObjectHandle ticker = world.SpawnBrain();
    REQUIRE(world.StartTree(ticker, tickBuilt.Value()));
    world.Frames(2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "L!", __LINE__);
    scene.control.For("T").condition = true;
    CHECK(world.RunUntil(
        [&]() noexcept {
            return scene.events.CountOf("H", ai_fixture::TestEventKind::Execute) == 1;
        },
        2));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "L! Lx H!", __LINE__);
}

// 5.8절: 상대 우선순위(같은 노드·실행 순번·stack 밖)와, 지금 task보다 낮은 우선순위 decorator의
// 평가 요청 Error 로그.
TEST(BehaviorTreeRun_RelativePriority) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(latent), B(D LowerPriority)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle b = MakeTask(scene, tree, "B");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "A")));
    REQUIRE(scene.AddChild(root, b));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        b, MakeDecorator(scene, tree, "D", BtFlowAbortMode::LowerPriority)));
    scene.control.For("A").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    // 돌지 않는 다른 트리: Other(selector) [O]
    const ObjectHandle otherTree = scene.Tree(2);
    const ObjectHandle other = scene.Node<BtSelector>(otherTree, "Other");
    REQUIRE(scene.SetRoot(otherTree, other));
    REQUIRE(scene.AddChild(other, MakeTask(scene, otherTree, "O")));
    auto otherBuilt = scene.Build(otherTree);
    REQUIRE(otherBuilt);
    const BehaviorTreeTemplate& outside = *otherBuilt.Value()->Template(0);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    world.Frames(1);

    auto checked = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        const BehaviorTreeTemplate& running = *value.RootTemplate();
        const BtRuntimeNode& taskA = *FindRuntimeNode(running, "A");
        const BtRuntimeNode& taskB = *FindRuntimeNode(running, "B");
        const BtRuntimeNode& outsideNode = *FindRuntimeNode(outside, "O");
        CHECK(value.CalculateRelativePriority(taskA, taskA) == BtNodeRelativePriority::Same);
        CHECK(value.CalculateRelativePriority(taskA, taskB) == BtNodeRelativePriority::Higher);
        CHECK(value.CalculateRelativePriority(taskB, taskA) == BtNodeRelativePriority::Lower);
        CHECK(value.CalculateRelativePriority(taskA, outsideNode) ==
              BtNodeRelativePriority::Higher);
        CHECK(value.CalculateRelativePriority(outsideNode, taskA) == BtNodeRelativePriority::Lower);

        // A가 도는 중 뒤 가지 decorator가 평가를 요청하면 Error다(UE ensure).
        const auto& decorator =
            *static_cast<const BtRuntimeDecorator*>(FindRuntimeNode(running, "D"));
        value.RequestBranchEvaluation(decorator);
        return true;
    });
    CHECK(checked && checked.Value());
    CHECK(logs.Count(LogLevel::Error, LowerPriorityRestartTemplate) == 1);
}

// 5.8절: main latent task와 배경 트리가 함께 돌고(Tick·상태·설명), main이 끝나면 배경 트리를
// 중단하고 composite 결과는 main 결과다.
TEST(BehaviorTreeRun_SimpleParallelAbortBackground) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [P(parallel) [M(latent), Back(sequence) [W(latent)]], C(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle parallel = scene.Node<BtSimpleParallel>(tree, "P");
    const ObjectHandle back = scene.Node<BtSequence>(tree, "Back");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, parallel));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "C")));
    REQUIRE(scene.AddChild(
        parallel, MakeTask(scene, tree, "M",
                           ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddChild(parallel, back));
    REQUIRE(scene.AddChild(back, MakeTask(scene, tree, "W", ai_fixture::TestNotifyTaskFinished)));
    scene.control.For("M").result = BtNodeResult::InProgress;
    scene.control.For("W").result = BtNodeResult::InProgress;
    scene.control.For("C").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("W", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit, "M! W!", __LINE__);
    CHECK(world.Status(brain, "M") == BtTaskStatus::Active);
    CHECK(world.Status(brain, "W") == BtTaskStatus::Active);
    CHECK(world.ActiveTasksAre(brain, "W (M)"));

    // main task는 배경 트리가 도는 동안 Tick을 받는다.
    const usize ticks = scene.events.CountOf("M", ai_fixture::TestEventKind::TickTask);
    world.Frames(3);
    CHECK(scene.events.CountOf("M", ai_fixture::TestEventKind::TickTask) == ticks + 3);

    // main이 실패로 끝나면 배경 트리를 중단하고 P가 실패해 C로 간다.
    scene.control.For("M").finishOnTick = true;
    scene.control.For("M").tickResult = BtNodeResult::Failed;
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("C", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "M! W! Mf Wx Wf C!", __LINE__);
    CHECK(scene.events.LastDetail("M", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Failed));
    CHECK(world.Status(brain, "M") == BtTaskStatus::Inactive);
    CHECK(world.ActiveTasksAre(brain, "C"));
}

// 5.8절: WaitForBackground는 main이 끝나도 배경 트리가 끝날 때까지 기다린다. main이 바로 성공하면
// 배경 트리를 한 번 돌린다. 배경 트리에 실행할 task가 없으면 탐색을 미뤄 무한 반복하지 않는다.
TEST(BehaviorTreeRun_SimpleParallelWaitForBackground) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // 트리마다 Root(selector) [P(parallel, Wait) [main, Back(sequence) [back task]]]
    const char* const mains[] = {"M", "I", "N"};
    const char* const backs[] = {"W", "V", "Z"};
    SharedPtr<const BehaviorTreeTemplateSet> sets[3];
    for (uint64 index = 0; index < 3; ++index) {
        const ObjectHandle tree = scene.Tree(index + 1);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        const ObjectHandle parallel = scene.Node<BtSimpleParallel>(tree, "P");
        const ObjectHandle back = scene.Node<BtSequence>(tree, "Back");
        const ObjectHandle backTask =
            MakeTask(scene, tree, backs[index],
                     ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished);
        scene.Get<BtSimpleParallel>(parallel)->finishMode = BtParallelMode::WaitForBackground;
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.AddChild(root, parallel));
        REQUIRE(scene.AddChild(
            parallel, MakeTask(scene, tree, mains[index],
                               ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished)));
        REQUIRE(scene.AddChild(parallel, back));
        REQUIRE(scene.AddChild(back, backTask));
        if (index == 2) {
            // 배경 트리에 실행할 task가 없다(DZ가 늘 거짓).
            REQUIRE(scene.AddDecorator<BtTaskNode>(backTask, MakeDecorator(scene, tree, "DZ")));
        }
        auto built = scene.Build(tree);
        REQUIRE(built);
        sets[index] = Move(built.Value());
    }

    scene.control.For("M").result = BtNodeResult::InProgress;
    scene.control.For("W").result = BtNodeResult::InProgress;
    scene.control.For("V").result = BtNodeResult::InProgress;
    scene.control.For("N").result = BtNodeResult::InProgress;
    scene.control.For("DZ").condition = false;

    BtWorld world;
    REQUIRE(world.Start());

    // main이 끝나도 배경 트리가 끝날 때까지 기다린다.
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, sets[0]));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("W", ai_fixture::TestEventKind::Execute) == 1;
    }));
    scene.control.For("M").finishOnTick = true;
    world.Frames(3);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "M! W! Mf", __LINE__);
    CHECK(world.Status(brain, "W") == BtTaskStatus::Active);
    scene.control.For("M").finishOnTick = false;
    scene.control.For("W").finishOnTick = true;
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("M", ai_fixture::TestEventKind::Execute) == 2;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "M! W! Mf Wf M!", __LINE__);
    world.StopTree(brain, BtStopMode::Forced);

    // main이 바로 성공하면 배경 트리를 한 번 돌린다.
    scene.events.Clear();
    const ObjectHandle instant = world.SpawnBrain();
    REQUIRE(world.StartTree(instant, sets[1]));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("V", ai_fixture::TestEventKind::Execute) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "I! If V!", __LINE__);
    CHECK(world.Status(instant, "I") == BtTaskStatus::Inactive);
    scene.control.For("V").finishOnTick = true;
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("I", ai_fixture::TestEventKind::Execute) == 2;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "I! If V! Vf I! If", __LINE__);
    world.StopTree(instant, BtStopMode::Forced);

    // 배경 트리에 실행할 task가 없으면 같은 탐색에서 배경을 다시 고를 때 탐색을 다음 Tick으로
    // 미룬다(Tick마다 조건을 한 번 본다).
    scene.events.Clear();
    const ObjectHandle empty = world.SpawnBrain();
    REQUIRE(world.StartTree(empty, sets[2]));
    world.Frames(4);
    CHECK(world.Started(empty));
    CHECK(world.Status(empty, "N") == BtTaskStatus::Active);
    CHECK(scene.events.CountOf("N", ai_fixture::TestEventKind::Execute) == 1);
    CHECK(scene.events.CountOf("Z", ai_fixture::TestEventKind::Execute) == 0);
    const usize tries = scene.events.CountOf("DZ", ai_fixture::TestEventKind::Condition);
    CHECK(tries >= 3);
    CHECK(tries <= 4);
}

// 5.8절: 높은 우선순위 중단은 배경 task를 중단하고 main task를 대기열 Remove로 중단한다. main의
// latent 중단은 새 task가 도는 동안 배경에서 Tick을 받고 FinishLatentAbort로 끝난다. main 가지
// decorator는 비활성 알림을 한 번 받는다. StopTree는 main과 배경 task를 모두 중단한다.
TEST(BehaviorTreeRun_SimpleParallelAbort) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [H(latent, DH LowerPriority), P(parallel) [M(latent, DM), Back(sequence) [W]]]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle h = MakeTask(scene, tree, "H");
    const ObjectHandle parallel = scene.Node<BtSimpleParallel>(tree, "P");
    const ObjectHandle back = scene.Node<BtSequence>(tree, "Back");
    const ObjectHandle m =
        MakeTask(scene, tree, "M", ai_fixture::TestNotifyTick | ai_fixture::TestNotifyTaskFinished);
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, h));
    REQUIRE(scene.AddChild(root, parallel));
    REQUIRE(scene.AddChild(parallel, m));
    REQUIRE(scene.AddChild(parallel, back));
    REQUIRE(scene.AddChild(back, MakeTask(scene, tree, "W", ai_fixture::TestNotifyTaskFinished)));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        h, MakeDecorator(scene, tree, "DH", BtFlowAbortMode::LowerPriority)));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(m, MakeDecorator(scene, tree, "DM", BtFlowAbortMode::None,
                                                        ai_fixture::TestNotifyDeactivation)));
    scene.control.For("H").result = BtNodeResult::InProgress;
    scene.control.For("M").result = BtNodeResult::InProgress;
    scene.control.For("M").abortResult = BtNodeResult::InProgress;
    scene.control.For("W").result = BtNodeResult::InProgress;
    scene.control.For("DH").condition = false;
    auto built = scene.Build(tree);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("W", ai_fixture::TestEventKind::Execute) == 1;
    }));

    // 앞 가지가 열리면 W를 중단하고 M은 배경에서 latent 중단에 들어간다. 대기열 적용 중 생긴 중단
    // 대기는 이미 고른 H의 실행을 막지 않는다(UE ProcessPendingExecution은 시작 때만 본다).
    scene.control.For("DH").condition = true;
    CHECK(world.FlowAbort(brain, "DH"));
    world.Frames(1);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "M! W! Wx Wf Mx H!", __LINE__);
    CHECK(world.Status(brain, "M") == BtTaskStatus::Aborting);
    CHECK(world.Status(brain, "H") == BtTaskStatus::Active);
    CHECK(world.ActiveTasksAre(brain, "H"));
    CHECK(scene.events.CountOf("DM", ai_fixture::TestEventKind::Deactivation) == 0);

    // M의 중단은 병렬 Tick에서 끝난다.
    scene.control.For("M").finishAbortOnTick = true;
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("M", ai_fixture::TestEventKind::TaskFinished) == 1;
    }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "M! W! Wx Wf Mx H! Mf",
                __LINE__);
    CHECK(world.Status(brain, "H") == BtTaskStatus::Active);
    CHECK(scene.events.LastDetail("M", ai_fixture::TestEventKind::TaskFinished) ==
          ResultDetail(BtNodeResult::Aborted));
    CHECK(scene.events.CountOf("DM", ai_fixture::TestEventKind::Deactivation) == 1);
    CHECK(world.Status(brain, "M") == BtTaskStatus::Inactive);
    world.StopTree(brain, BtStopMode::Forced);

    // StopTree는 병렬 main과 배경 task를 모두 중단한다.
    scene.events.Clear();
    scene.control.For("DH").condition = false;
    scene.control.For("M").abortResult = BtNodeResult::Aborted;
    const ObjectHandle stopped = world.SpawnBrain();
    REQUIRE(world.StartTree(stopped, built.Value()));
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("W", ai_fixture::TestEventKind::Execute) == 1;
    }));
    world.StopTree(stopped);
    ExpectTrace(scene.events, ExecuteBit | AbortBit | FinishedBit, "M! W! Mx Mf Wx Wf", __LINE__);
    CHECK(!world.Started(stopped));
}

} // namespace ai_behavior_tree_execution_tests_file

} // namespace rocks::test
