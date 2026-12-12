#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Ai/AiModule.h>
#include <Ai/BehaviorTree/BehaviorTree.generated.h>
#include <Ai/BehaviorTree/BehaviorTree.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/BehaviorTree/BtAuxiliaryNode.generated.h>
#include <Ai/BehaviorTree/BtCompositeNode.generated.h>
#include <Ai/BehaviorTree/BtDecorator.generated.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.generated.h>
#include <Ai/BehaviorTree/BtNode.generated.h>
#include <Ai/BehaviorTree/BtService.generated.h>
#include <Ai/BehaviorTree/BtTaskNode.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehavior.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehaviorDynamic.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <AiTestFixtures/TestComposite.generated.h>
#include <AiTestFixtures/TestComposite.h>
#include <AiTestFixtures/TestDecorator.generated.h>
#include <AiTestFixtures/TestDecorator.h>
#include <AiTestFixtures/TestService.generated.h>
#include <AiTestFixtures/TestService.h>
#include <AiTestFixtures/TestTask.generated.h>
#include <AiTestFixtures/TestTask.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <string.h>

// behavior tree template 시험이다(Docs/Design/AiRuntime 3.9절, CR31 AI2a): 실행 순번(UE
// InitializeNodeHelper 순서)·부모·깊이·가지 번호, memory 배치(정렬·크기·순번), 빈 참조 건너뜀과
// 실패 전파(누수 없음), 정적 하위 트리 묶음(순환·상한)과 root decorator 주입·연산 합치기, 중단 모드
// 고침, blackboard 풀기, 에디터 패키지 왕복.
namespace rocks::test {

namespace ai_behavior_tree_template_tests_file {

namespace {

// 패키지 id다(FixedId 하위 값).
constexpr uint64 TreeIdBase = 0x6100;
constexpr uint64 BoardIdBase = 0x6200;
// 상한 시험의 사슬 트리 id 시작이다.
constexpr uint64 ChainIdBase = 0x7000;
constexpr usize PathCapacity = 64;

constexpr const char* MissingServiceTemplate =
    "{Asset} has missing service node! (parent: {Parent})";
constexpr const char* MissingDecoratorTemplate =
    "{Asset} has missing decorator node! (parent: {Parent}, branch: {Branch})";
constexpr const char* MissingChildTemplate =
    "{Asset} has missing child node! (parent: {Parent}, branch: {Branch})";
constexpr const char* InvalidChildTemplate =
    "{Asset} has child node ({Node}) that is not a composite or task! (parent: {Parent}, branch: "
    "{Branch})";
constexpr const char* InjectFailedTemplate =
    "{Asset} can't inject decorator from {Subtree}! (parent: {Parent}, branch: {Branch})";
constexpr const char* NoRootTemplate = "Behavior tree ({Asset}) has no root node";
constexpr const char* CreateFailedTemplate =
    "Behavior tree ({Asset}) node ({Node}) can't be created: {Error}";
constexpr const char* WrongKindTemplate =
    "Behavior tree ({Asset}) node ({Node}) created a runtime node of another kind";
constexpr const char* AbortModeTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) can't use abort mode {Mode} under {Parent}";
constexpr const char* SubtreeLimitTemplate =
    "Behavior tree ({Asset}) reaches more than {Limit} subtrees";
constexpr const char* AlignmentTemplate =
    "Behavior tree ({Asset}) node ({Node}) has invalid memory alignment {Alignment}";

// --- 로그 기록 ---

class TreeLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct TreeLogs {
    TreeLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TreeLogCapture capture;
    LogSystem logs;
};

// --- 에셋 만들기 ---

// Ai와 fixture 노드 타입을 등록한 에셋 환경이다. 노드는 트리 에셋 하위 객체다.
struct TreeEnv {
    TreeEnv() noexcept
        : registry(*env.source), access(registry.OwnerAccess()), packages(env.allocator) {
        registered = env.Ready() && RegisterAiTypes(env.modules).IsOk() &&
                     generated::AiTestFixtures::RegisterModuleTypes(env.modules).IsOk();
    }

    Name N(StringView text) noexcept {
        auto interned = env.names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    // id 패키지(에디터)와 그 대표 에셋 T를 만든다.
    template <class T>
    ObjectHandle MakeAsset(uint64 id) noexcept {
        auto made = NewPackage(registry, access, asset_test::FixedId(id), PackageKind::Editor);
        if (!made) {
            return {};
        }

        const ObjectHandle package = made.Value().Handle();
        if (!packages.TryPushBack(Move(made.Value()))) {
            return {};
        }

        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), package, "");
    }

    ObjectHandle Tree(uint64 id) noexcept {
        return MakeAsset<BehaviorTree>(TreeIdBase + id);
    }

    // 트리 하위 객체 노드 T를 만든다(이름은 트리 안에서 고유한 번호).
    template <class T>
    ObjectHandle Node(ObjectHandle tree) noexcept {
        char name[PathCapacity];
        const usize length = FormatNodeName(name, ++nodeCounter);
        const ObjectHandle node =
            asset_test::Make<T>(registry, GeneratedType<T>::Id(), tree, StringView(name, length));
        if constexpr (requires(T& data) { data.liveCounter; }) {
            T* data = Get<T>(node);
            if (data != nullptr) {
                data->liveCounter = &live;
            }
        }

        return node;
    }

    template <class T>
    ObjectHandle Node(ObjectHandle tree, StringView nodeName) noexcept {
        const ObjectHandle node = Node<T>(tree);
        T* data = asset_test::Pointer<T>(registry, node);
        if (data == nullptr || !data->nodeName.TryAssign(nodeName)) {
            return {};
        }

        return node;
    }

    static usize FormatNodeName(char (&out)[PathCapacity], uint32 number) noexcept {
        const char prefix[] = "Node";
        usize length = 0;
        for (const char letter : prefix) {
            if (letter != 0) {
                out[length++] = letter;
            }
        }

        char digits[16];
        usize count = 0;
        do {
            digits[count++] = static_cast<char>('0' + number % 10);
            number /= 10;
        } while (number != 0);

        while (count != 0) {
            out[length++] = digits[--count];
        }

        return length;
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(registry, handle);
    }

    bool SetRoot(ObjectHandle tree, ObjectHandle root) noexcept {
        return asset_test::WithBorrow<BehaviorTree>(
            registry, tree, [&](BehaviorTree& data) noexcept {
                return registry.SetReference(access, tree, data.rootNode, root).IsOk();
            });
    }

    bool SetBoard(ObjectHandle tree, ObjectHandle board) noexcept {
        return asset_test::WithBorrow<BehaviorTree>(
            registry, tree, [&](BehaviorTree& data) noexcept {
                return registry.SetReference(access, tree, data.blackboardAsset, board).IsOk();
            });
    }

    bool AddChild(ObjectHandle composite, ObjectHandle child) noexcept {
        return asset_test::WithBorrow<BtCompositeNode>(
            registry, composite, [&](BtCompositeNode& data) noexcept {
                return registry.AddReference(access, composite, data.children, child).IsOk();
            });
    }

    // owner(BtCompositeNode 또는 BtTaskNode)에 service를 더한다.
    template <class Owner>
    bool AddService(ObjectHandle owner, ObjectHandle service) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, data.services, service).IsOk();
        });
    }

    // owner(BtCompositeNode 또는 BtTaskNode)로 들어가는 가지에 decorator를 더한다.
    template <class Owner>
    bool AddDecorator(ObjectHandle owner, ObjectHandle decorator) noexcept {
        return asset_test::WithBorrow<Owner>(registry, owner, [&](Owner& data) noexcept {
            return registry.AddReference(access, owner, data.decorators, decorator).IsOk();
        });
    }

    template <class Owner>
    bool AddOp(ObjectHandle owner, BtDecoratorLogicOp operation, uint16 number) noexcept {
        Owner* data = Get<Owner>(owner);
        if (data == nullptr) {
            return false;
        }

        BtDecoratorLogic op;
        op.operation = operation;
        op.number = number;
        return data->decoratorOps.TryPushBack(op).IsOk();
    }

    bool SetSubtree(ObjectHandle task, ObjectHandle subtree) noexcept {
        return asset_test::WithBorrow<BtTaskRunBehavior>(
            registry, task, [&](BtTaskRunBehavior& data) noexcept {
                return registry.SetReference(access, task, data.behaviorAsset, subtree).IsOk();
            });
    }

    bool SetDefaultSubtree(ObjectHandle task, ObjectHandle subtree) noexcept {
        return asset_test::WithBorrow<BtTaskRunBehaviorDynamic>(
            registry, task, [&](BtTaskRunBehaviorDynamic& data) noexcept {
                return registry.SetReference(access, task, data.defaultBehaviorAsset, subtree)
                    .IsOk();
            });
    }

    // decorator를 flowAbortMode로 만든다.
    ObjectHandle Decorator(ObjectHandle tree, BtFlowAbortMode mode) noexcept {
        const ObjectHandle decorator = Node<ai_fixture::TestDecorator>(tree);
        ai_fixture::TestDecorator* data = Get<ai_fixture::TestDecorator>(decorator);
        if (data == nullptr) {
            return {};
        }

        data->flowAbortMode = mode;
        return decorator;
    }

    // name·kind key를 가진 blackboard에 key를 더한다.
    bool AddKey(ObjectHandle board, StringView name, BlackboardKeyKind kind) noexcept {
        BlackboardData* data = Get<BlackboardData>(board);
        if (data == nullptr) {
            return false;
        }

        auto added = data->keys.TryEmplaceBack(env.allocator);
        if (!added) {
            return false;
        }

        added.Value()->entryName = N(name);
        added.Value()->keyType.kind = kind;
        return true;
    }

    Result<SharedPtr<const BehaviorTreeTemplateSet>> Build(ObjectHandle tree) noexcept {
        return BuildBehaviorTreeTemplates(registry, access, tree, env.allocator);
    }

    asset_test::AssetEnv env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    Array<RootRef<Package>> packages;
    uint32 nodeCounter = 0;
    // 살아 있는 시험 실행 노드 수다(시험 노드가 센다).
    int32 live = 0;
    bool registered = false;
};

// 노드 자리가 기대와 같은가.
bool Placed(const BtRuntimeNode* node, BtRuntimeNodeKind kind, BtExecutionIndex parent,
            uint8 depth) noexcept {
    return node != nullptr && node->Kind() == kind && node->Parent() == parent &&
           node->TreeDepth() == depth;
}

uint8 AuxiliaryChildIndex(const BtRuntimeNode* node) noexcept {
    return static_cast<const BtRuntimeAuxiliary*>(node)->ChildIndex();
}

const BtRuntimeComposite* Composite(const BehaviorTreeTemplate& tree,
                                    BtExecutionIndex index) noexcept {
    const BtRuntimeNode* node = tree.Node(index);
    return node != nullptr && node->Kind() == BtRuntimeNodeKind::Composite
               ? static_cast<const BtRuntimeComposite*>(node)
               : nullptr;
}

const BtRuntimeDecorator* Decorator(const BehaviorTreeTemplate& tree,
                                    BtExecutionIndex index) noexcept {
    const BtRuntimeNode* node = tree.Node(index);
    return node != nullptr && node->Kind() == BtRuntimeNodeKind::Decorator
               ? static_cast<const BtRuntimeDecorator*>(node)
               : nullptr;
}

bool SameIndices(Span<const BtExecutionIndex> actual,
                 std::initializer_list<BtExecutionIndex> expected) noexcept {
    if (actual.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const BtExecutionIndex value : expected) {
        if (actual[index++] != value) {
            return false;
        }
    }

    return true;
}

struct OpPair {
    BtDecoratorLogicOp operation;
    uint16 number;
};

bool SameOps(Span<const BtDecoratorLogic> actual, std::initializer_list<OpPair> expected) noexcept {
    if (actual.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const OpPair& pair : expected) {
        const BtDecoratorLogic& op = actual[index++];
        if (op.operation != pair.operation || op.number != pair.number) {
            return false;
        }
    }

    return true;
}

bool Is(StringView actual, StringView expected) noexcept {
    return actual == expected;
}

// 두 template의 노드 순번·이름·자리·memory가 같은가.
bool SameTemplates(const BehaviorTreeTemplate& left, const BehaviorTreeTemplate& right) noexcept {
    if (left.NodeCount() != right.NodeCount() ||
        left.InstanceMemorySize() != right.InstanceMemorySize() ||
        left.InstanceMemoryAlignment() != right.InstanceMemoryAlignment()) {
        return false;
    }

    for (usize index = 0; index < left.NodeCount(); ++index) {
        const BtRuntimeNode& a = *left.Node(index);
        const BtRuntimeNode& b = *right.Node(index);
        if (a.Kind() != b.Kind() || a.Parent() != b.Parent() || a.TreeDepth() != b.TreeDepth() ||
            a.MemoryOffset() != b.MemoryOffset() || a.NodeType() != b.NodeType() ||
            !(a.NodeName() == b.NodeName())) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(BehaviorTree_ExecutionOrder) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle rootService = scene.Node<ai_fixture::TestService>(tree);
    const ObjectHandle sequence = scene.Node<BtSequence>(tree);
    const ObjectHandle sequenceService = scene.Node<ai_fixture::TestService>(tree);
    const ObjectHandle first = scene.Node<ai_fixture::TestDecorator>(tree);
    const ObjectHandle second = scene.Node<ai_fixture::TestDecorator>(tree);
    const ObjectHandle taskOne = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle taskOneDecorator = scene.Node<ai_fixture::TestDecorator>(tree);
    const ObjectHandle taskOneService = scene.Node<ai_fixture::TestService>(tree);
    const ObjectHandle taskTwo = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle taskThree = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle taskThreeDecorator = scene.Node<ai_fixture::TestDecorator>(tree);
    const ObjectHandle taskThreeService = scene.Node<ai_fixture::TestService>(tree);
    // 뿌리의 decorator는 root decorator다(트리를 직접 실행하면 무시 — 순번이 없다).
    const ObjectHandle rootDecorator = scene.Node<ai_fixture::TestDecorator>(tree);
    REQUIRE(!root.IsNull() && !taskThreeService.IsNull() && !rootDecorator.IsNull());
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(root, rootDecorator));
    REQUIRE(scene.AddService<BtCompositeNode>(root, rootService));
    REQUIRE(scene.AddChild(root, sequence));
    REQUIRE(scene.AddChild(root, taskThree));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(sequence, first));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(sequence, second));
    REQUIRE(scene.AddService<BtCompositeNode>(sequence, sequenceService));
    REQUIRE(scene.AddChild(sequence, taskOne));
    REQUIRE(scene.AddChild(sequence, taskTwo));
    REQUIRE(scene.AddDecorator<BtTaskNode>(taskOne, taskOneDecorator));
    REQUIRE(scene.AddService<BtTaskNode>(taskOne, taskOneService));
    REQUIRE(scene.AddDecorator<BtTaskNode>(taskThree, taskThreeDecorator));
    REQUIRE(scene.AddService<BtTaskNode>(taskThree, taskThreeService));
    REQUIRE(scene.AddOp<BtTaskNode>(taskThree, BtDecoratorLogicOp::Not, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(taskThree, BtDecoratorLogicOp::Test, 0));
    // 기반 클래스 필드는 만들기가 옮긴다.
    scene.Get<BtCompositeNode>(root)->applyDecoratorScope = true;
    scene.Get<BtService>(rootService)->interval = 2.0f;
    scene.Get<BtService>(rootService)->randomDeviation = 0.25f;
    scene.Get<BtService>(rootService)->callTickOnSearchStart = true;
    scene.Get<BtService>(rootService)->restartTimerOnEachActivation = true;
    scene.Get<BtDecorator>(first)->inverseCondition = true;
    scene.Get<BtTaskNode>(taskOne)->ignoreRestartSelf = true;

    auto built = scene.Build(tree);
    REQUIRE(built);
    const BehaviorTreeTemplateSet& set = *built.Value();
    REQUIRE(set.TemplateCount() == 1);
    const BehaviorTreeTemplate& made = *set.Template(0);
    CHECK(made.IsRunnable());
    CHECK(made.Asset() == tree);
    CHECK(made.Blackboard().Get() == nullptr);
    // UE 순서: 노드 → composite service → 가지마다 [decorator → task service → 자식].
    REQUIRE(made.NodeCount() == 13);
    constexpr BtExecutionIndex None = InvalidBtExecutionIndex;
    CHECK(Placed(made.Node(0), BtRuntimeNodeKind::Composite, None, 0));
    CHECK(Placed(made.Node(1), BtRuntimeNodeKind::Service, 0, 0));
    CHECK(Placed(made.Node(2), BtRuntimeNodeKind::Decorator, 0, 0));
    CHECK(Placed(made.Node(3), BtRuntimeNodeKind::Decorator, 0, 0));
    CHECK(Placed(made.Node(4), BtRuntimeNodeKind::Composite, 0, 1));
    CHECK(Placed(made.Node(5), BtRuntimeNodeKind::Service, 4, 1));
    CHECK(Placed(made.Node(6), BtRuntimeNodeKind::Decorator, 4, 1));
    CHECK(Placed(made.Node(7), BtRuntimeNodeKind::Service, 4, 1));
    CHECK(Placed(made.Node(8), BtRuntimeNodeKind::Task, 4, 2));
    CHECK(Placed(made.Node(9), BtRuntimeNodeKind::Task, 4, 2));
    CHECK(Placed(made.Node(10), BtRuntimeNodeKind::Decorator, 0, 0));
    CHECK(Placed(made.Node(11), BtRuntimeNodeKind::Service, 0, 0));
    CHECK(Placed(made.Node(12), BtRuntimeNodeKind::Task, 0, 1));
    for (usize index = 0; index < made.NodeCount(); ++index) {
        CHECK(made.Node(index)->ExecutionIndex() == index);
    }

    // 가지 번호: composite service는 OwnedByComposite, decorator·task service는 가지.
    CHECK(AuxiliaryChildIndex(made.Node(1)) == BtChildOwnedByComposite);
    CHECK(AuxiliaryChildIndex(made.Node(2)) == 0);
    CHECK(AuxiliaryChildIndex(made.Node(3)) == 0);
    CHECK(AuxiliaryChildIndex(made.Node(5)) == BtChildOwnedByComposite);
    CHECK(AuxiliaryChildIndex(made.Node(6)) == 0);
    CHECK(AuxiliaryChildIndex(made.Node(7)) == 0);
    CHECK(AuxiliaryChildIndex(made.Node(10)) == 1);
    CHECK(AuxiliaryChildIndex(made.Node(11)) == 1);

    const BtRuntimeComposite* rootNode = made.Root();
    REQUIRE(rootNode != nullptr && rootNode == Composite(made, 0));
    CHECK(rootNode->LastExecutionIndex() == 12);
    CHECK(rootNode->ApplyDecoratorScope());
    REQUIRE(rootNode->ChildCount() == 2);
    CHECK(rootNode->Children()[0].node == 4);
    CHECK(rootNode->Children()[1].node == 12);
    CHECK(SameIndices(rootNode->Services(), {1}));
    CHECK(SameIndices(rootNode->Decorators(), {2, 3, 10}));
    CHECK(SameIndices(rootNode->ChildDecorators(0), {2, 3}));
    CHECK(SameIndices(rootNode->ChildDecorators(1), {10}));
    CHECK(rootNode->ChildDecorators(2).IsEmpty());
    CHECK(rootNode->ChildDecoratorOps(0).IsEmpty());
    CHECK(SameOps(rootNode->ChildDecoratorOps(1),
                  {{BtDecoratorLogicOp::Not, 1}, {BtDecoratorLogicOp::Test, 0}}));

    const BtRuntimeComposite* sequenceNode = Composite(made, 4);
    REQUIRE(sequenceNode != nullptr);
    CHECK(sequenceNode->LastExecutionIndex() == 9);
    CHECK(!sequenceNode->ApplyDecoratorScope());
    CHECK(SameIndices(sequenceNode->Services(), {5}));
    CHECK(SameIndices(sequenceNode->ChildDecorators(0), {6}));
    CHECK(sequenceNode->ChildDecorators(1).IsEmpty());
    REQUIRE(sequenceNode->ChildCount() == 2);
    CHECK(sequenceNode->Children()[0].node == 8);
    CHECK(sequenceNode->Children()[1].node == 9);
    CHECK(!sequenceNode->CanAbortLowerPriority());
    CHECK(rootNode->CanAbortLowerPriority() && rootNode->CanAbortSelf());

    const auto* taskOneNode = static_cast<const BtRuntimeTask*>(made.Node(8));
    CHECK(SameIndices(taskOneNode->Services(), {7}));
    CHECK(taskOneNode->IgnoreRestartSelf());
    CHECK(static_cast<const BtRuntimeTask*>(made.Node(9))->Services().IsEmpty());
    CHECK(SameIndices(static_cast<const BtRuntimeTask*>(made.Node(12))->Services(), {11}));

    const auto* service = static_cast<const BtRuntimeService*>(made.Node(1));
    CHECK(service->Interval() == 2.0f);
    CHECK(service->RandomDeviation() == 0.25f);
    CHECK(service->CallTickOnSearchStart() && service->RestartTimerOnEachActivation());
    CHECK(service->NotifyTick() && service->TickIntervals() && service->NotifyOnSearch());
    const auto* otherService = static_cast<const BtRuntimeService*>(made.Node(5));
    CHECK(otherService->Interval() == 0.5f && otherService->RandomDeviation() == 0.1f);
    CHECK(!otherService->CallTickOnSearchStart());
    CHECK(Decorator(made, 2)->InverseCondition());
    CHECK(!Decorator(made, 3)->InverseCondition());
    CHECK(!Decorator(made, 2)->IsInjected());

    // 이름: nodeName, 비면 클래스 이름.
    CHECK(Is(made.Node(0)->NodeName(), "Root"));
    CHECK(Is(made.Node(0)->NodeTypeName(), "BtSelector"));
    CHECK(made.Node(0)->NodeType() == GeneratedType<BtSelector>::Id());
    CHECK(Is(made.Node(4)->NodeName(), "BtSequence"));
    CHECK(Is(made.Node(8)->NodeName(), "TestTask"));
    CHECK(made.Node(8)->NodeType() == GeneratedType<ai_fixture::TestTask>::Id());
    String description(scene.env.allocator);
    REQUIRE(made.Node(0)->StaticDescription(description));
    CHECK(Is(description.View(), "BtSelector"));
    CHECK(!made.AssetName().IsEmpty());
    CHECK(logs.capture.count == 0);
}

TEST(BehaviorTree_MemoryLayout) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(2);
    const ObjectHandle root = scene.Node<ai_fixture::TestComposite>(tree);
    const ObjectHandle service = scene.Node<ai_fixture::TestService>(tree);
    const ObjectHandle wide = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle narrow = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle aligned = scene.Node<ai_fixture::TestDecorator>(tree);
    const ObjectHandle empty = scene.Node<ai_fixture::TestTask>(tree);
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddService<BtCompositeNode>(root, service));
    REQUIRE(scene.AddChild(root, wide));
    REQUIRE(scene.AddChild(root, narrow));
    REQUIRE(scene.AddDecorator<BtTaskNode>(narrow, aligned));
    REQUIRE(scene.AddChild(root, empty));
    // 0 root 12/4, 1 service 4/4(+ tick 간격 8), 2 wide 24/8(+ tick 간격 8), 3 aligned 16/16,
    // 4 narrow 3/1, 5 empty 0/1.
    scene.Get<ai_fixture::TestComposite>(root)->memorySize = 12;
    scene.Get<ai_fixture::TestComposite>(root)->memoryAlignment = 4;
    scene.Get<ai_fixture::TestService>(service)->memorySize = 4;
    scene.Get<ai_fixture::TestService>(service)->memoryAlignment = 4;
    scene.Get<ai_fixture::TestTask>(wide)->memorySize = 24;
    scene.Get<ai_fixture::TestTask>(wide)->memoryAlignment = 8;
    scene.Get<ai_fixture::TestTask>(wide)->tickIntervals = true;
    scene.Get<ai_fixture::TestDecorator>(aligned)->memorySize = 16;
    scene.Get<ai_fixture::TestDecorator>(aligned)->memoryAlignment = 16;
    scene.Get<ai_fixture::TestTask>(narrow)->memorySize = 3;

    auto built = scene.Build(tree);
    REQUIRE(built);
    const BehaviorTreeTemplate& made = *built.Value()->Template(0);
    REQUIRE(made.NodeCount() == 6);
    // 정렬 내림차순(16, 8, 4, 4, 1, 1), 같으면 크기 내림차순, 같으면 순번 오름차순:
    // aligned 0, wide 16(special 16·instance 24), root 48, service 60(special 60·instance 68),
    // narrow 72, empty 75.
    CHECK(made.Node(3)->SpecialMemoryOffset() == 0 && made.Node(3)->MemoryOffset() == 0);
    CHECK(made.Node(2)->SpecialMemoryOffset() == 16 && made.Node(2)->MemoryOffset() == 24);
    CHECK(made.Node(2)->SpecialMemorySize() == sizeof(BtTickIntervalMemory));
    CHECK(made.Node(0)->SpecialMemoryOffset() == 48 && made.Node(0)->MemoryOffset() == 48);
    CHECK(made.Node(1)->SpecialMemoryOffset() == 60 && made.Node(1)->MemoryOffset() == 68);
    CHECK(made.Node(4)->MemoryOffset() == 72);
    CHECK(made.Node(5)->MemoryOffset() == 75);
    CHECK(made.InstanceMemorySize() == 75);
    CHECK(made.InstanceMemoryAlignment() == 16);
    for (usize index = 0; index < made.NodeCount(); ++index) {
        const BtRuntimeNode& node = *made.Node(index);
        CHECK(node.MemoryOffset() % node.InstanceMemoryAlignment() == 0);
        CHECK(node.MemoryOffset() + node.InstanceMemorySize() <= made.InstanceMemorySize());
    }

    // 정렬이 2의 거듭제곱이 아니면 거부한다.
    scene.Get<ai_fixture::TestTask>(narrow)->memoryAlignment = 3;
    auto rejected = scene.Build(tree);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, AlignmentTemplate) == 1);
}

TEST(BehaviorTree_MissingNodesSkipped) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(3);
    const ObjectHandle root = scene.Node<BtSelector>(tree);
    const ObjectHandle service = scene.Node<ai_fixture::TestService>(tree);
    const ObjectHandle task = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle decorator = scene.Node<ai_fixture::TestDecorator>(tree);
    const ObjectHandle stray = scene.Node<ai_fixture::TestDecorator>(tree);
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddService<BtCompositeNode>(root, ObjectHandle{}));
    REQUIRE(scene.AddService<BtCompositeNode>(root, service));
    REQUIRE(scene.AddChild(root, ObjectHandle{}));
    // children은 BtNode라 decorator도 넣을 수 있다(composite·task가 아니면 건너뛴다).
    REQUIRE(scene.AddChild(root, stray));
    REQUIRE(scene.AddChild(root, task));
    REQUIRE(scene.AddDecorator<BtTaskNode>(task, ObjectHandle{}));
    REQUIRE(scene.AddDecorator<BtTaskNode>(task, decorator));
    REQUIRE(scene.AddService<BtTaskNode>(task, ObjectHandle{}));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const BehaviorTreeTemplate& made = *built.Value()->Template(0);
        REQUIRE(made.NodeCount() == 4);
        CHECK(Placed(made.Node(1), BtRuntimeNodeKind::Service, 0, 0));
        CHECK(Placed(made.Node(2), BtRuntimeNodeKind::Decorator, 0, 0));
        CHECK(Placed(made.Node(3), BtRuntimeNodeKind::Task, 0, 1));
        // 건너뛴 가지는 번호를 받지 않는다.
        REQUIRE(made.Root()->ChildCount() == 1);
        CHECK(AuxiliaryChildIndex(made.Node(2)) == 0);
        CHECK(logs.Count(LogLevel::Warning, MissingServiceTemplate) == 2);
        CHECK(logs.Count(LogLevel::Warning, MissingDecoratorTemplate) == 1);
        CHECK(logs.Count(LogLevel::Warning, MissingChildTemplate) == 1);
        CHECK(logs.Count(LogLevel::Warning, InvalidChildTemplate) == 1);
        CHECK(scene.live == 3);
    }

    CHECK(scene.live == 0);

    // 뿌리 없음·null 트리는 InvalidArgument다.
    const ObjectHandle rootless = scene.Tree(4);
    auto noRoot = scene.Build(rootless);
    REQUIRE(!noRoot);
    CHECK(noRoot.Error() == ErrorCode::InvalidArgument);
    auto nullTree = scene.Build(ObjectHandle{});
    REQUIRE(!nullTree);
    CHECK(nullTree.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, NoRootTemplate) == 2);

    // 노드 만들기 실패는 그 오류로 실패하고 만든 노드를 모두 소멸한다.
    const ObjectHandle failing = scene.Node<ai_fixture::TestDecorator>(tree);
    scene.Get<ai_fixture::TestDecorator>(failing)->failCreate = true;
    REQUIRE(scene.AddDecorator<BtTaskNode>(task, failing));
    auto failed = scene.Build(tree);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, CreateFailedTemplate) == 1);
    CHECK(scene.live == 0);
    scene.Get<ai_fixture::TestDecorator>(failing)->failCreate = false;

    // 에셋 노드 종류와 다른 실행 노드는 InvalidArgument다.
    scene.Get<ai_fixture::TestTask>(task)->wrongKind = true;
    auto wrong = scene.Build(tree);
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, WrongKindTemplate) == 1);
    CHECK(scene.live == 0);
}

TEST(BehaviorTree_SubtreesCollected) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle main = scene.Tree(10);
    const ObjectHandle plain = scene.Tree(11);
    const ObjectHandle orGroup = scene.Tree(12);
    const ObjectHandle negated = scene.Tree(13);
    const ObjectHandle dynamicTree = scene.Tree(14);

    // main: root Selector(root decorator 하나 — 직접 실행엔 무시), 가지 여섯.
    const ObjectHandle mainRoot = scene.Node<BtSelector>(main);
    const ObjectHandle mainRootDecorator = scene.Node<ai_fixture::TestDecorator>(main);
    REQUIRE(scene.SetRoot(main, mainRoot));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(mainRoot, mainRootDecorator));
    // 0: plain, 가지 decorator 없음(연산 둘 다 없음 → 연산 없음).
    const ObjectHandle runPlain = scene.Node<BtTaskRunBehavior>(main);
    // 1: plain, decorator 하나 + 연산(Not, Test 0), 주입 연산 없음.
    const ObjectHandle runPlainOps = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle plainOpsDecorator = scene.Node<ai_fixture::TestDecorator>(main);
    // 2: orGroup, decorator 둘(연산 없음), 주입 연산 있음.
    const ObjectHandle runOr = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle orFirst = scene.Node<ai_fixture::TestDecorator>(main);
    const ObjectHandle orSecond = scene.Node<ai_fixture::TestDecorator>(main);
    // 3: negated, decorator 하나 + 연산(Test 0), 주입 연산 있음.
    const ObjectHandle runNegated = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle negatedDecorator = scene.Node<ai_fixture::TestDecorator>(main);
    // 4: negated, decorator 없음, 주입 연산 있음.
    const ObjectHandle runNegatedBare = scene.Node<BtTaskRunBehavior>(main);
    // 5: 동적 하위 트리(주입 없음).
    const ObjectHandle runDynamic = scene.Node<BtTaskRunBehaviorDynamic>(main);
    for (const ObjectHandle child :
         {runPlain, runPlainOps, runOr, runNegated, runNegatedBare, runDynamic}) {
        REQUIRE(scene.AddChild(mainRoot, child));
    }

    REQUIRE(scene.SetSubtree(runPlain, plain));
    REQUIRE(scene.SetSubtree(runPlainOps, plain));
    REQUIRE(scene.AddDecorator<BtTaskNode>(runPlainOps, plainOpsDecorator));
    REQUIRE(scene.AddOp<BtTaskNode>(runPlainOps, BtDecoratorLogicOp::Not, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(runPlainOps, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.SetSubtree(runOr, orGroup));
    REQUIRE(scene.AddDecorator<BtTaskNode>(runOr, orFirst));
    REQUIRE(scene.AddDecorator<BtTaskNode>(runOr, orSecond));
    REQUIRE(scene.SetSubtree(runNegated, negated));
    REQUIRE(scene.AddDecorator<BtTaskNode>(runNegated, negatedDecorator));
    REQUIRE(scene.AddOp<BtTaskNode>(runNegated, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.SetSubtree(runNegatedBare, negated));
    REQUIRE(scene.SetDefaultSubtree(runDynamic, dynamicTree));
    scene.Get<BtTaskRunBehaviorDynamic>(runDynamic)->injectionTag = scene.N("Combat");

    // plain: root Sequence(root decorator 둘, 연산 없음), 자식 RunBehavior → main(순환)과 task.
    const ObjectHandle plainRoot = scene.Node<BtSequence>(plain);
    const ObjectHandle plainBack = scene.Node<BtTaskRunBehavior>(plain);
    const ObjectHandle plainTask = scene.Node<ai_fixture::TestTask>(plain);
    REQUIRE(scene.SetRoot(plain, plainRoot));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(plainRoot,
                                                scene.Node<ai_fixture::TestDecorator>(plain)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(plainRoot,
                                                scene.Node<ai_fixture::TestDecorator>(plain)));
    REQUIRE(scene.AddChild(plainRoot, plainBack));
    REQUIRE(scene.AddChild(plainRoot, plainTask));
    REQUIRE(scene.SetSubtree(plainBack, main));

    // orGroup: root decorator 둘 + 연산(Or 2, Test 0, Test 1).
    const ObjectHandle orRoot = scene.Node<BtSelector>(orGroup);
    REQUIRE(scene.SetRoot(orGroup, orRoot));
    REQUIRE(scene.AddChild(orRoot, scene.Node<ai_fixture::TestTask>(orGroup)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(orRoot,
                                                scene.Node<ai_fixture::TestDecorator>(orGroup)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(orRoot,
                                                scene.Node<ai_fixture::TestDecorator>(orGroup)));
    REQUIRE(scene.AddOp<BtCompositeNode>(orRoot, BtDecoratorLogicOp::Or, 2));
    REQUIRE(scene.AddOp<BtCompositeNode>(orRoot, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.AddOp<BtCompositeNode>(orRoot, BtDecoratorLogicOp::Test, 1));

    // negated: root decorator 하나와 빈 자리 하나 + 연산(Not 1, Test 0).
    const ObjectHandle negatedRoot = scene.Node<BtSelector>(negated);
    REQUIRE(scene.SetRoot(negated, negatedRoot));
    REQUIRE(scene.AddChild(negatedRoot, scene.Node<ai_fixture::TestTask>(negated)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(negatedRoot,
                                                scene.Node<ai_fixture::TestDecorator>(negated)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(negatedRoot, ObjectHandle{}));
    REQUIRE(scene.AddOp<BtCompositeNode>(negatedRoot, BtDecoratorLogicOp::Not, 1));
    REQUIRE(scene.AddOp<BtCompositeNode>(negatedRoot, BtDecoratorLogicOp::Test, 0));

    // dynamicTree: root decorator가 있어도 동적 하위 트리는 주입하지 않는다(UE).
    const ObjectHandle dynamicRoot = scene.Node<BtSelector>(dynamicTree);
    REQUIRE(scene.SetRoot(dynamicTree, dynamicRoot));
    REQUIRE(scene.AddChild(dynamicRoot, scene.Node<ai_fixture::TestTask>(dynamicTree)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(
        dynamicRoot, scene.Node<ai_fixture::TestDecorator>(dynamicTree)));

    auto built = scene.Build(main);
    REQUIRE(built);
    const BehaviorTreeTemplateSet& set = *built.Value();
    // 너비 우선 번호: main 0, 만나는 순서로 plain 1, orGroup 2, negated 3, dynamicTree 4.
    REQUIRE(set.TemplateCount() == 5);
    CHECK(set.Template(0)->Asset() == main);
    CHECK(set.Find(plain) == 1);
    CHECK(set.Find(orGroup) == 2);
    CHECK(set.Find(negated) == 3);
    CHECK(set.Find(dynamicTree) == 4);
    CHECK(set.Find(ObjectHandle{}) == InvalidBtTemplateIndex);
    CHECK(set.Template(5) == nullptr);

    const BehaviorTreeTemplate& made = *set.Template(0);
    const BtRuntimeComposite& root = *made.Root();
    REQUIRE(root.ChildCount() == 6);
    // 가지 0: plain root decorator 둘 주입(연산 없음).
    CHECK(root.ChildDecorators(0).Size() == 2);
    CHECK(root.ChildDecoratorOps(0).IsEmpty());
    for (const BtExecutionIndex index : root.ChildDecorators(0)) {
        const BtRuntimeDecorator* injected = Decorator(made, index);
        REQUIRE(injected != nullptr);
        CHECK(injected->IsInjected());
        CHECK(injected->Parent() == 0 && injected->ChildIndex() == 0);
    }

    // 가지 1: [And 2, Not 1, Test 0, And 2, Test 1, Test 2].
    CHECK(root.ChildDecorators(1).Size() == 3);
    CHECK(!Decorator(made, root.ChildDecorators(1)[0])->IsInjected());
    CHECK(Decorator(made, root.ChildDecorators(1)[1])->IsInjected());
    CHECK(SameOps(root.ChildDecoratorOps(1), {{BtDecoratorLogicOp::And, 2},
                                              {BtDecoratorLogicOp::Not, 1},
                                              {BtDecoratorLogicOp::Test, 0},
                                              {BtDecoratorLogicOp::And, 2},
                                              {BtDecoratorLogicOp::Test, 1},
                                              {BtDecoratorLogicOp::Test, 2}}));
    // 가지 2: [And 3, Test 0, Test 1, Or 2, Test 2, Test 3].
    CHECK(root.ChildDecorators(2).Size() == 4);
    CHECK(SameOps(root.ChildDecoratorOps(2), {{BtDecoratorLogicOp::And, 3},
                                              {BtDecoratorLogicOp::Test, 0},
                                              {BtDecoratorLogicOp::Test, 1},
                                              {BtDecoratorLogicOp::Or, 2},
                                              {BtDecoratorLogicOp::Test, 2},
                                              {BtDecoratorLogicOp::Test, 3}}));
    // 가지 3: [And 2, Test 0, Not 1, Test 1](빈 root decorator 자리는 건너뜀).
    CHECK(root.ChildDecorators(3).Size() == 2);
    CHECK(SameOps(root.ChildDecoratorOps(3), {{BtDecoratorLogicOp::And, 2},
                                              {BtDecoratorLogicOp::Test, 0},
                                              {BtDecoratorLogicOp::Not, 1},
                                              {BtDecoratorLogicOp::Test, 1}}));
    // 가지 4: [Not 1, Test 0].
    CHECK(root.ChildDecorators(4).Size() == 1);
    CHECK(SameOps(root.ChildDecoratorOps(4),
                  {{BtDecoratorLogicOp::Not, 1}, {BtDecoratorLogicOp::Test, 0}}));
    // 가지 5: 동적 하위 트리는 주입하지 않는다.
    CHECK(root.ChildDecorators(5).IsEmpty());
    CHECK(logs.Count(LogLevel::Warning, InjectFailedTemplate) == 2);

    // 하위 트리 실행 노드는 묶음 번호를 가진다.
    const auto* plainRun =
        static_cast<const BtRuntimeRunBehavior*>(made.Node(root.Children()[0].node));
    CHECK(plainRun->SubtreeTemplate() == 1);
    CHECK(static_cast<const BtRuntimeRunBehavior*>(made.Node(root.Children()[2].node))
              ->SubtreeTemplate() == 2);
    const auto* dynamicRun =
        static_cast<const BtRuntimeRunBehaviorDynamic*>(made.Node(root.Children()[5].node));
    CHECK(dynamicRun->DefaultSubtreeTemplate() == 4);
    CHECK(dynamicRun->InjectionTag() == scene.N("Combat"));

    // main의 root decorator는 main template에 없다(직접 실행엔 무시): 노드 수 = 뿌리 1 + 가지
    // 6 + decorator(0: 2, 1: 1+2, 2: 2+2, 3: 1+1, 4: 1) = 19.
    CHECK(made.NodeCount() == 19);

    // 순환: plain의 RunBehavior는 main(0번)을 가리키고 main root decorator를 주입받는다.
    const BehaviorTreeTemplate& plainMade = *set.Template(1);
    const BtRuntimeComposite& plainRootNode = *plainMade.Root();
    REQUIRE(plainRootNode.ChildCount() == 2);
    CHECK(static_cast<const BtRuntimeRunBehavior*>(plainMade.Node(plainRootNode.Children()[0].node))
              ->SubtreeTemplate() == 0);
    CHECK(plainRootNode.ChildDecorators(0).Size() == 1);
    // plain의 root decorator 둘은 plain template에 없다.
    CHECK(plainMade.NodeCount() == 4);

    // 묶음 수 상한: 사슬 257개(각 트리가 다음을 실행한다).
    constexpr uint32 ChainLength = MaxBehaviorTreeTemplates + 1;
    ObjectHandle previousRun;
    ObjectHandle chainHead;
    for (uint32 index = 0; index < ChainLength; ++index) {
        const ObjectHandle link = scene.MakeAsset<BehaviorTree>(ChainIdBase + index);
        const ObjectHandle linkRoot = scene.Node<BtSelector>(link);
        const ObjectHandle linkRun = scene.Node<BtTaskRunBehavior>(link);
        REQUIRE(scene.SetRoot(link, linkRoot));
        REQUIRE(scene.AddChild(linkRoot, linkRun));
        if (previousRun.IsNull()) {
            chainHead = link;
        } else {
            REQUIRE(scene.SetSubtree(previousRun, link));
        }

        previousRun = linkRun;
    }

    auto tooMany = scene.Build(chainHead);
    REQUIRE(!tooMany);
    CHECK(tooMany.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, SubtreeLimitTemplate) == 1);
}

TEST(BehaviorTree_FlowAbortModeFixed) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(20);
    const ObjectHandle subtree = scene.Tree(21);
    const ObjectHandle root = scene.Node<BtSelector>(tree);
    REQUIRE(scene.SetRoot(tree, root));

    // 가지 0: 낮은 우선순위 중단을 못 하는 composite.
    const ObjectHandle noLower = scene.Node<ai_fixture::TestComposite>(tree);
    scene.Get<ai_fixture::TestComposite>(noLower)->canAbortLowerPriority = false;
    const ObjectHandle noLowerTask = scene.Node<ai_fixture::TestTask>(tree);
    REQUIRE(scene.AddChild(root, noLower));
    REQUIRE(scene.AddChild(noLower, noLowerTask));
    for (const BtFlowAbortMode mode : {BtFlowAbortMode::Both, BtFlowAbortMode::LowerPriority,
                                       BtFlowAbortMode::Self, BtFlowAbortMode::None}) {
        REQUIRE(scene.AddDecorator<BtTaskNode>(noLowerTask, scene.Decorator(tree, mode)));
    }

    // 가지 1: 자기 중단을 못 하는 composite.
    const ObjectHandle noSelf = scene.Node<ai_fixture::TestComposite>(tree);
    scene.Get<ai_fixture::TestComposite>(noSelf)->canAbortSelf = false;
    const ObjectHandle noSelfTask = scene.Node<ai_fixture::TestTask>(tree);
    REQUIRE(scene.AddChild(root, noSelf));
    REQUIRE(scene.AddChild(noSelf, noSelfTask));
    for (const BtFlowAbortMode mode :
         {BtFlowAbortMode::Both, BtFlowAbortMode::Self, BtFlowAbortMode::LowerPriority}) {
        REQUIRE(scene.AddDecorator<BtTaskNode>(noSelfTask, scene.Decorator(tree, mode)));
    }

    // 가지 2: Sequence(UE CanAbortLowerPriority 거짓).
    const ObjectHandle sequence = scene.Node<BtSequence>(tree);
    const ObjectHandle sequenceTask = scene.Node<ai_fixture::TestTask>(tree);
    REQUIRE(scene.AddChild(root, sequence));
    REQUIRE(scene.AddChild(sequence, sequenceTask));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(sequenceTask, scene.Decorator(tree, BtFlowAbortMode::Both)));

    // 가지 3: 둘 다 못 하는 composite와 하위 트리 주입(부모 트리 composite 기준).
    const ObjectHandle neither = scene.Node<ai_fixture::TestComposite>(tree);
    scene.Get<ai_fixture::TestComposite>(neither)->canAbortLowerPriority = false;
    scene.Get<ai_fixture::TestComposite>(neither)->canAbortSelf = false;
    const ObjectHandle neitherTask = scene.Node<ai_fixture::TestTask>(tree);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(tree);
    REQUIRE(scene.AddChild(root, neither));
    REQUIRE(scene.AddChild(neither, neitherTask));
    REQUIRE(scene.AddChild(neither, run));
    REQUIRE(
        scene.AddDecorator<BtTaskNode>(neitherTask, scene.Decorator(tree, BtFlowAbortMode::Both)));
    REQUIRE(scene.SetSubtree(run, subtree));
    const ObjectHandle subtreeRoot = scene.Node<BtSelector>(subtree);
    REQUIRE(scene.SetRoot(subtree, subtreeRoot));
    REQUIRE(scene.AddChild(subtreeRoot, scene.Node<ai_fixture::TestTask>(subtree)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(subtreeRoot,
                                                scene.Decorator(subtree, BtFlowAbortMode::Self)));

    auto built = scene.Build(tree);
    REQUIRE(built);
    const BehaviorTreeTemplate& made = *built.Value()->Template(0);
    const BtRuntimeComposite& rootNode = *made.Root();
    REQUIRE(rootNode.ChildCount() == 4);
    const auto modes = [&](BtExecutionIndex composite, usize branch) noexcept {
        Array<BtFlowAbortMode> out(scene.env.allocator);
        for (const BtExecutionIndex index : Composite(made, composite)->ChildDecorators(branch)) {
            (void)out.TryPushBack(Decorator(made, index)->FlowAbortMode());
        }

        return out;
    };
    const auto same = [](const Array<BtFlowAbortMode>& actual,
                         std::initializer_list<BtFlowAbortMode> expected) noexcept {
        if (actual.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const BtFlowAbortMode mode : expected) {
            if (actual[index++] != mode) {
                return false;
            }
        }

        return true;
    };
    CHECK(same(modes(rootNode.Children()[0].node, 0),
               {BtFlowAbortMode::Self, BtFlowAbortMode::None, BtFlowAbortMode::Self,
                BtFlowAbortMode::None}));
    CHECK(same(
        modes(rootNode.Children()[1].node, 0),
        {BtFlowAbortMode::LowerPriority, BtFlowAbortMode::None, BtFlowAbortMode::LowerPriority}));
    CHECK(same(modes(rootNode.Children()[2].node, 0), {BtFlowAbortMode::Self}));
    CHECK(same(modes(rootNode.Children()[3].node, 0), {BtFlowAbortMode::None}));
    // 주입 decorator(Self)는 부모 트리의 composite(neither)에서 None이 된다.
    const Array<BtFlowAbortMode> injected = modes(rootNode.Children()[3].node, 1);
    CHECK(same(injected, {BtFlowAbortMode::None}));
    // 고친 값마다 Warning: 2 + 2 + 1 + 1 + 주입 1.
    CHECK(logs.Count(LogLevel::Warning, AbortModeTemplate) == 7);

    // 하위 트리를 직접 만들면 root decorator가 없어 고칠 것이 없다.
    auto direct = scene.Build(subtree);
    REQUIRE(direct);
    CHECK(logs.Count(LogLevel::Warning, AbortModeTemplate) == 7);
}

TEST(BehaviorTree_BlackboardResolved) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    // first: Count(0) Int, Flag(1) Bool. second: Spot(0) Vector, Count(1) Int.
    const ObjectHandle first = scene.MakeAsset<BlackboardData>(BoardIdBase + 1);
    const ObjectHandle second = scene.MakeAsset<BlackboardData>(BoardIdBase + 2);
    REQUIRE(scene.AddKey(first, "Count", BlackboardKeyKind::Int));
    REQUIRE(scene.AddKey(first, "Flag", BlackboardKeyKind::Bool));
    REQUIRE(scene.AddKey(second, "Spot", BlackboardKeyKind::Vector));
    REQUIRE(scene.AddKey(second, "Count", BlackboardKeyKind::Int));

    const ObjectHandle main = scene.Tree(30);
    const ObjectHandle other = scene.Tree(31);
    const ObjectHandle sharing = scene.Tree(32);
    const ObjectHandle bare = scene.Tree(33);
    REQUIRE(scene.SetBoard(main, first));
    REQUIRE(scene.SetBoard(other, second));
    REQUIRE(scene.SetBoard(sharing, first));

    // main: task(Flag)·decorator(Count), RunBehavior → other, 동적 → sharing, 동적 → bare.
    const ObjectHandle mainRoot = scene.Node<BtSelector>(main);
    const ObjectHandle task = scene.Node<ai_fixture::TestTask>(main);
    const ObjectHandle decorator = scene.Node<ai_fixture::TestDecorator>(main);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle runShared = scene.Node<BtTaskRunBehaviorDynamic>(main);
    const ObjectHandle runBare = scene.Node<BtTaskRunBehaviorDynamic>(main);
    REQUIRE(scene.SetRoot(main, mainRoot));
    REQUIRE(scene.AddChild(mainRoot, task));
    REQUIRE(scene.AddChild(mainRoot, run));
    REQUIRE(scene.AddChild(mainRoot, runShared));
    REQUIRE(scene.AddChild(mainRoot, runBare));
    REQUIRE(scene.AddDecorator<BtTaskNode>(task, decorator));
    REQUIRE(scene.SetSubtree(run, other));
    REQUIRE(scene.SetDefaultSubtree(runShared, sharing));
    REQUIRE(scene.SetDefaultSubtree(runBare, bare));
    scene.Get<ai_fixture::TestTask>(task)->targetKey.selectedKeyName = scene.N("Flag");
    scene.Get<ai_fixture::TestDecorator>(decorator)->key.selectedKeyName = scene.N("Count");

    // other: root decorator(Count — 주입되면 main blackboard로 푼다), task(Spot).
    const ObjectHandle otherRoot = scene.Node<BtSelector>(other);
    const ObjectHandle otherTask = scene.Node<ai_fixture::TestTask>(other);
    const ObjectHandle otherRootDecorator = scene.Node<ai_fixture::TestDecorator>(other);
    REQUIRE(scene.SetRoot(other, otherRoot));
    REQUIRE(scene.AddChild(otherRoot, otherTask));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(otherRoot, otherRootDecorator));
    scene.Get<ai_fixture::TestTask>(otherTask)->targetKey.selectedKeyName = scene.N("Spot");
    scene.Get<ai_fixture::TestDecorator>(otherRootDecorator)->key.selectedKeyName =
        scene.N("Count");

    // sharing·bare: task 하나(bare는 blackboard가 없어 key를 풀지 않는다).
    const ObjectHandle sharingRoot = scene.Node<BtSelector>(sharing);
    REQUIRE(scene.SetRoot(sharing, sharingRoot));
    REQUIRE(scene.AddChild(sharingRoot, scene.Node<ai_fixture::TestTask>(sharing)));
    const ObjectHandle bareRoot = scene.Node<BtSelector>(bare);
    const ObjectHandle bareTask = scene.Node<ai_fixture::TestTask>(bare);
    REQUIRE(scene.SetRoot(bare, bareRoot));
    REQUIRE(scene.AddChild(bareRoot, bareTask));
    scene.Get<ai_fixture::TestTask>(bareTask)->targetKey.selectedKeyName = scene.N("Flag");

    auto built = scene.Build(main);
    REQUIRE(built);
    const BehaviorTreeTemplateSet& set = *built.Value();
    REQUIRE(set.TemplateCount() == 4);
    const BehaviorTreeTemplate& mainMade = *set.Template(0);
    const BehaviorTreeTemplate& otherMade = *set.Template(set.Find(other));
    const BehaviorTreeTemplate& sharingMade = *set.Template(set.Find(sharing));
    const BehaviorTreeTemplate& bareMade = *set.Template(set.Find(bare));
    REQUIRE(mainMade.Blackboard().Get() != nullptr && otherMade.Blackboard().Get() != nullptr);
    CHECK(mainMade.Blackboard()->Asset() == first);
    CHECK(otherMade.Blackboard()->Asset() == second);
    // 같은 blackboard 에셋은 묶음 안에서 한 번 만든다.
    CHECK(sharingMade.Blackboard().Get() == mainMade.Blackboard().Get());
    CHECK(bareMade.Blackboard().Get() == nullptr);

    const BtRuntimeComposite& mainRootNode = *mainMade.Root();
    const BtExecutionIndex taskIndex = mainRootNode.Children()[0].node;
    const auto* taskNode =
        static_cast<const ai_fixture::TestTaskRuntime*>(mainMade.Node(taskIndex));
    CHECK(taskNode->Key() == 1);
    const auto* decoratorNode = static_cast<const ai_fixture::TestDecoratorRuntime*>(
        mainMade.Node(mainRootNode.ChildDecorators(0)[0]));
    CHECK(decoratorNode->Key() == 0);
    // 주입 decorator는 부모 트리(main) blackboard로 푼다: Count = 0(other에서는 1).
    REQUIRE(mainRootNode.ChildDecorators(1).Size() == 1);
    const auto* injected = static_cast<const ai_fixture::TestDecoratorRuntime*>(
        mainMade.Node(mainRootNode.ChildDecorators(1)[0]));
    CHECK(injected->IsInjected());
    CHECK(injected->Key() == 0);
    // other 자신의 task는 other blackboard로 푼다: Spot = 0.
    const auto* otherTaskNode = static_cast<const ai_fixture::TestTaskRuntime*>(
        otherMade.Node(otherMade.Root()->Children()[0].node));
    CHECK(otherTaskNode->Key() == 0);
    const auto* bareTaskNode = static_cast<const ai_fixture::TestTaskRuntime*>(
        bareMade.Node(bareMade.Root()->Children()[0].node));
    CHECK(bareTaskNode->Key() == InvalidBlackboardKey);
}

TEST(BehaviorTreeAsset_PackageRoundTrip) {
    TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeEnv scene;
    REQUIRE(scene.registered);
    const uint64 mainId = TreeIdBase + 40;
    const uint64 subtreeId = TreeIdBase + 41;
    const uint64 boardId = BoardIdBase + 40;
    const ObjectHandle board = scene.MakeAsset<BlackboardData>(boardId);
    REQUIRE(scene.AddKey(board, "Count", BlackboardKeyKind::Int));
    const ObjectHandle main = scene.MakeAsset<BehaviorTree>(mainId);
    const ObjectHandle subtree = scene.MakeAsset<BehaviorTree>(subtreeId);
    REQUIRE(scene.SetBoard(main, board));

    const ObjectHandle root = scene.Node<BtSelector>(main, "Root");
    const ObjectHandle service = scene.Node<ai_fixture::TestService>(main);
    const ObjectHandle task = scene.Node<ai_fixture::TestTask>(main);
    const ObjectHandle decorator = scene.Node<ai_fixture::TestDecorator>(main);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle dynamicRun = scene.Node<BtTaskRunBehaviorDynamic>(main);
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddService<BtCompositeNode>(root, service));
    REQUIRE(scene.AddChild(root, task));
    REQUIRE(scene.AddChild(root, run));
    REQUIRE(scene.AddChild(root, dynamicRun));
    REQUIRE(scene.AddDecorator<BtTaskNode>(task, decorator));
    REQUIRE(scene.AddOp<BtTaskNode>(task, BtDecoratorLogicOp::Not, 1));
    REQUIRE(scene.AddOp<BtTaskNode>(task, BtDecoratorLogicOp::Test, 0));
    REQUIRE(scene.SetSubtree(run, subtree));
    REQUIRE(scene.SetDefaultSubtree(dynamicRun, subtree));
    scene.Get<ai_fixture::TestTask>(task)->memorySize = 12;
    scene.Get<ai_fixture::TestTask>(task)->memoryAlignment = 4;
    scene.Get<ai_fixture::TestTask>(task)->targetKey.selectedKeyName = scene.N("Count");
    scene.Get<BtTaskNode>(task)->ignoreRestartSelf = true;
    scene.Get<BtService>(service)->interval = 1.5f;
    scene.Get<BtDecorator>(decorator)->flowAbortMode = BtFlowAbortMode::Both;
    scene.Get<BtDecorator>(decorator)->inverseCondition = true;
    scene.Get<BtTaskRunBehaviorDynamic>(dynamicRun)->injectionTag = scene.N("Combat");
    const ObjectHandle subtreeRoot = scene.Node<BtSequence>(subtree);
    REQUIRE(scene.SetRoot(subtree, subtreeRoot));
    REQUIRE(scene.AddChild(subtreeRoot, scene.Node<ai_fixture::TestTask>(subtree)));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(subtreeRoot,
                                                scene.Decorator(subtree, BtFlowAbortMode::Self)));

    asset_test::AssetEnv& env = scene.env;
    constexpr usize FileCount = 3;
    const ObjectHandle packages[FileCount] = {
        scene.packages[1].Handle(), scene.packages[2].Handle(), scene.packages[0].Handle()};
    Array<uint8> saved[FileCount] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                     Array<uint8>(env.allocator)};
    for (usize index = 0; index < FileCount; ++index) {
        saved[index] = asset_test::Write(env.allocator, *env.source, packages[index],
                                         asset_test::EditorOptions());
        REQUIRE(!saved[index].IsEmpty());
    }

    // 하위 트리·blackboard는 다른 패키지의 Hard 의존이다.
    const auto hardDependency = [&](const Array<uint8>& file, AssetId asset) noexcept {
        auto contents = ReadPackage(env.allocator, file.View(),
                                    asset_test::LoadOptions(PackageKind::Editor).read);
        if (!contents) {
            return false;
        }

        for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
            if (entry.asset == asset && entry.kind == PackageDependencyKind::Hard) {
                return true;
            }
        }

        return false;
    };
    CHECK(hardDependency(saved[0], asset_test::FixedId(subtreeId)));
    CHECK(hardDependency(saved[0], asset_test::FixedId(boardId)));

    Array<uint8> files[FileCount] = {asset_test::Copy(env.allocator, saved[0].View()),
                                     asset_test::Copy(env.allocator, saved[1].View()),
                                     asset_test::Copy(env.allocator, saved[2].View())};
    RootRef<Object> roots[FileCount];
    ObjectHandle loadedPackages[FileCount];
    REQUIRE(asset_test::LoadAll(
        env, *env.target, Span<Array<uint8>>(files, FileCount), PackageKind::Editor, nullptr,
        Span<RootRef<Object>>(roots, FileCount), Span<ObjectHandle>(loadedPackages, FileCount)));
    ObjectHandle loaded[FileCount];
    for (usize index = 0; index < FileCount; ++index) {
        auto asset =
            env.target->FindObject(env.target->OwnerAccess(), loadedPackages[index], StringView());
        REQUIRE(asset);
        loaded[index] = asset.Value();
    }

    ObjectRegistry& target = *env.target;
    const BehaviorTree* loadedMain = asset_test::Pointer<BehaviorTree>(target, loaded[0]);
    REQUIRE(loadedMain != nullptr);
    CHECK(loadedMain->blackboardAsset.Handle() == loaded[2]);
    const BtCompositeNode* loadedRoot =
        asset_test::Pointer<BtCompositeNode>(target, loadedMain->rootNode.Handle());
    REQUIRE(loadedRoot != nullptr);
    CHECK(loadedRoot->nodeName.View() == StringView("Root"));
    REQUIRE(loadedRoot->children.Size() == 3 && loadedRoot->services.Size() == 1);
    const BtService* loadedService =
        asset_test::Pointer<BtService>(target, loadedRoot->services[0]);
    REQUIRE(loadedService != nullptr);
    CHECK(loadedService->interval == 1.5f);
    const ai_fixture::TestTask* loadedTask =
        asset_test::Pointer<ai_fixture::TestTask>(target, loadedRoot->children[0]);
    REQUIRE(loadedTask != nullptr);
    CHECK(loadedTask->memorySize == 12 && loadedTask->memoryAlignment == 4);
    CHECK(loadedTask->ignoreRestartSelf);
    CHECK(loadedTask->targetKey.selectedKeyName == scene.N("Count"));
    CHECK(SameOps(loadedTask->decoratorOps.View(),
                  {{BtDecoratorLogicOp::Not, 1}, {BtDecoratorLogicOp::Test, 0}}));
    REQUIRE(loadedTask->decorators.Size() == 1);
    const BtDecorator* loadedDecorator =
        asset_test::Pointer<BtDecorator>(target, loadedTask->decorators[0]);
    REQUIRE(loadedDecorator != nullptr);
    CHECK(loadedDecorator->flowAbortMode == BtFlowAbortMode::Both);
    CHECK(loadedDecorator->inverseCondition);
    const BtTaskRunBehavior* loadedRun =
        asset_test::Pointer<BtTaskRunBehavior>(target, loadedRoot->children[1]);
    REQUIRE(loadedRun != nullptr);
    CHECK(loadedRun->behaviorAsset.Handle() == loaded[1]);
    const BtTaskRunBehaviorDynamic* loadedDynamic =
        asset_test::Pointer<BtTaskRunBehaviorDynamic>(target, loadedRoot->children[2]);
    REQUIRE(loadedDynamic != nullptr);
    CHECK(loadedDynamic->defaultBehaviorAsset.Handle() == loaded[1]);
    CHECK(loadedDynamic->injectionTag == scene.N("Combat"));

    // 재저장 byte가 같다.
    for (usize index = 0; index < 2; ++index) {
        auto contents = ReadPackage(env.allocator, saved[index].View(),
                                    asset_test::LoadOptions(PackageKind::Editor).read);
        REQUIRE(contents);
        const Array<uint8> resaved = asset_test::ResaveAsRead(
            env.allocator, target, loadedPackages[index], contents.Value());
        CHECK(asset_test::SameBytes(saved[index].View(), resaved.View()));
    }

    // 로드한 에셋의 template이 원본과 같다.
    auto original = scene.Build(main);
    auto reloaded =
        BuildBehaviorTreeTemplates(target, target.OwnerAccess(), loaded[0], env.allocator);
    REQUIRE(original && reloaded);
    REQUIRE(original.Value()->TemplateCount() == 2 && reloaded.Value()->TemplateCount() == 2);
    CHECK(SameTemplates(*original.Value()->Template(0), *reloaded.Value()->Template(0)));
    CHECK(SameTemplates(*original.Value()->Template(1), *reloaded.Value()->Template(1)));
    const BtRuntimeComposite& reloadedRoot = *reloaded.Value()->Template(0)->Root();
    CHECK(reloadedRoot.ChildDecorators(1).Size() == 1);
    const auto* reloadedTask = static_cast<const ai_fixture::TestTaskRuntime*>(
        reloaded.Value()->Template(0)->Node(reloadedRoot.Children()[0].node));
    CHECK(reloadedTask->Key() == 0);
}

} // namespace ai_behavior_tree_template_tests_file

} // namespace rocks::test
