#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCompareBlackboardEntries.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCompareBlackboardEntries.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConditionalLoop.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConditionalLoop.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCooldown.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCooldown.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorForceSuccess.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorForceSuccess.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsBlackboardEntryOfClass.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsBlackboardEntryOfClass.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoop.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoop.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoopUntil.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoopUntil.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTimeLimit.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTimeLimit.h>
#include <Ai/BehaviorTree/Tasks/BtTaskFinishWithResult.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskFinishWithResult.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueBool.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueBool.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueClass.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueClass.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueEnum.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueEnum.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueFloat.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueFloat.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueInt.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueInt.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueName.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueName.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueObject.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueObject.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueRotator.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueRotator.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueString.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueString.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueStruct.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueStruct.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueVector.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueVector.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWaitBlackboardTime.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWaitBlackboardTime.h>
#include <Ai/Blackboard/BlackboardTypes.generated.h>
#include <Base/InitializerList.h>

#include <stdio.h>
#include <string.h>

// AI4a 표준 decorator·task 시험이다(Docs/Design/AiRuntime 8.7절): 값 또는 key 풀기·읽기, blackboard
// 조건과 관찰 중단, 반복·쿨다운·시간 제한·결과 바꿈, 중단 모드 고침, 결과·대기·key 쓰기 task.
namespace rocks::test::ai_bt_run {

namespace ai_bt_standard_node_tests_file {

constexpr const char* KeyMissingTemplate =
    "{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) that doesn't "
    "exist in blackboard ({Blackboard}); using the default value";
constexpr const char* KeyKindTemplate =
    "{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) but the type "
    "doesn't match in blackboard ({Blackboard}); using the default value";
constexpr const char* KeyNoBoardTemplate =
    "{Property} in node ({Node}) in behavior tree ({Tree}) is bound to key ({Key}) but the "
    "behavior tree has no blackboard; using the default value";
constexpr const char* SelectorNoBoardTemplate =
    "Behavior tree ({Tree}) node ({Node}) uses a blackboard key but the tree has no blackboard";
constexpr const char* AbortFixTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) doesn't allow flow abort mode ({Mode}); using "
    "({Fixed})";
constexpr const char* SetKeyFailedTemplate =
    "Behavior tree ({Asset}) task ({Node}) could not set blackboard key ({Key}): {Error}";
constexpr const char* LoopClampTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) loop count {Count} is outside {Min}-{Max}; using "
    "{Clamped}";

// 시험 쿨다운·제한·대기 시간(초)이다.
constexpr float CooldownSeconds = 0.5f;
constexpr float ShortSeconds = 0.2f;
constexpr float WaitSeconds = 0.25f;
constexpr float WaitDeviation = 0.1f;
// 시간을 재는 frame 상한이다.
constexpr int TimedFrameLimit = 120;
// 무한 반복 timeout(초)이다.
constexpr float LoopTimeout = 0.1f;
// 반복 시험 frame 상한이다(한 번 반복이 한 frame — 255회 반복이 들어간다).
constexpr int LoopRunFrames = 300;
// 반복 횟수 상한이다(UE uint8).
constexpr uint32 LoopMaxCount = 255;
// 설명 비교 실패 글자 크기다.
constexpr usize DescriptionBytes = 256;

// board에 key를 더하고 그 종류 설정을 준다(없으면 null).
BlackboardKeyType* AddBoardKey(ai_bt_test::TreeEnv& scene, ObjectHandle board, StringView name,
                               BlackboardKeyKind kind) noexcept {
    if (!scene.AddKey(board, name, kind)) {
        return nullptr;
    }

    BlackboardData* data = scene.Get<BlackboardData>(board);
    return &data->keys[data->keys.Size() - 1].keyType;
}

// name 노드를 만들고 configure로 값을 정한다.
template <class T, class Configure>
ObjectHandle MakeNode(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                      Configure&& configure) noexcept {
    const ObjectHandle node = scene.Node<T>(tree, name);
    T* data = scene.Get<T>(node);
    if (data != nullptr) {
        configure(*data);
    }

    return node;
}

// task에 decorator를 단 task를 만든다.
ObjectHandle DecoratedTask(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView task,
                           ObjectHandle decorator) noexcept {
    const ObjectHandle node = MakeTask(scene, tree, task);
    return scene.AddDecorator<BtTaskNode>(node, decorator) ? node : ObjectHandle{};
}

ObjectHandle BoardOf(BtWorld& world, ObjectHandle brain) noexcept {
    auto actor = world.Current().With<BehaviorTreeComponent>(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
    return actor ? world.Current().FindComponent<BlackboardComponent>(actor.Value())
                 : ObjectHandle{};
}

template <class Function>
auto OnBoard(BtWorld& world, ObjectHandle brain, Function&& function) noexcept {
    return world.Current().With<BlackboardComponent>(BoardOf(world, brain),
                                                     Forward<Function>(function));
}

// blackboard를 단 brain을 만들고 set의 blackboard로 값을 만든다(시작은 하지 않는다).
ObjectHandle BoardBrain(BtWorld& world,
                        const SharedPtr<const BehaviorTreeTemplateSet>& set) noexcept {
    const ObjectHandle brain = world.SpawnBrain(true);
    auto initialized = OnBoard(world, brain, [&](BlackboardComponent& value) noexcept {
        return value.InitializeBlackboard(set->Template(0)->Blackboard());
    });
    return initialized ? brain : ObjectHandle{};
}

// 실행 노드 name의 정적 설명이 expected인지 본다(다르면 실제 글자를 실패로 남긴다).
void ExpectDescription(const BehaviorTreeTemplateSet& set, StringView name, StringView expected,
                       int line) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    if (node != nullptr && node->StaticDescription(text) && text.View() == expected) {
        return;
    }

    char message[DescriptionBytes]{};
    const StringView view = text.View();
    const usize bytes =
        view.ByteCount() < DescriptionBytes - 1 ? view.ByteCount() : DescriptionBytes - 1;
    memcpy(message, view.Data(), bytes);
    RecordFailure(node != nullptr ? message : "node not found", __FILE__, line);
}

// 실행 decorator name의 중단 모드다.
BtFlowAbortMode RuntimeAbortMode(const BehaviorTreeTemplateSet& set, StringView name) noexcept {
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    return node != nullptr && node->Kind() == BtRuntimeNodeKind::Decorator
               ? static_cast<const BtRuntimeDecorator*>(node)->FlowAbortMode()
               : BtFlowAbortMode::None;
}

// done이 참이 되기까지 돈 frame 수다(상한이면 -1).
template <class Predicate>
int FramesUntil(BtWorld& world, Predicate&& done) noexcept {
    for (int frame = 0; frame <= TimedFrameLimit; ++frame) {
        if (done()) {
            return frame;
        }

        world.Frames(1);
    }

    return -1;
}

uint32 Executions(const ai_bt_test::TreeEnv& scene, StringView name) noexcept {
    return scene.events.CountOf(name, ai_fixture::TestEventKind::Execute);
}

// value가 [low, high]인지 본다(밖이면 실제 값을 실패로 남긴다).
void ExpectRange(int value, int low, int high, int line) noexcept {
    if (value >= low && value <= high) {
        return;
    }

    char message[DescriptionBytes]{};
    (void)snprintf(message, sizeof(message), "value %d is outside %d-%d", value, low, high);
    RecordFailure(message, __FILE__, line);
}

// --- 값 또는 key ---

// 8.2절: 값 key는 만들 때 이름으로 풀린다. 없는 key·종류 다름·blackboard 없음은 Warning 뒤 기본값을
// 쓰고, Enum은 enum 형식이, Object는 baseClass 파생이 맞아야 한다.
TEST(BtValueOrKey_Resolve) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "Time", BlackboardKeyKind::Float));
    REQUIRE(AddBoardKey(scene, board, "Count", BlackboardKeyKind::Int));
    BlackboardKeyType* result = AddBoardKey(scene, board, "Result", BlackboardKeyKind::Enum);
    REQUIRE(result != nullptr);
    result->enumType = TypeIdOf<BtNodeResult>();
    BlackboardKeyType* restart = AddBoardKey(scene, board, "Restart", BlackboardKeyKind::Enum);
    REQUIRE(restart != nullptr);
    restart->enumType = TypeIdOf<BtBlackboardRestart>();
    BlackboardKeyType* pawn = AddBoardKey(scene, board, "Pawn", BlackboardKeyKind::Object);
    REQUIRE(pawn != nullptr);
    pawn->baseClass = TypeIdOf<Pawn>();
    REQUIRE(AddBoardKey(scene, board, "Thing", BlackboardKeyKind::Object));

    // Root(sequence) [W1(Time), W2(Missing), W3(Count), W4(상수), F1(Result), F2(Restart),
    //                 O1(Pawn ⊂ Actor), O2(Thing ⊄ Actor)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    const char* const waitKeys[] = {"Time", "Missing", "Count"};
    const char* const waitNames[] = {"W1", "W2", "W3"};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(scene.AddChild(root, MakeNode<BtTaskWait>(scene, tree, waitNames[index],
                                                          [&](BtTaskWait& data) noexcept {
                                                              data.waitTime.key =
                                                                  scene.N(waitKeys[index]);
                                                          })));
    }

    REQUIRE(
        scene.AddChild(root, MakeNode<BtTaskWait>(scene, tree, "W4", [](BtTaskWait& data) noexcept {
                           data.waitTime.defaultValue = 2.5f;
                           data.randomDeviation.defaultValue = 0.5f;
                       })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskFinishWithResult>(
                                     scene, tree, "F1", [&](BtTaskFinishWithResult& data) noexcept {
                                         data.result.key = scene.N("Result");
                                     })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskFinishWithResult>(
                                     scene, tree, "F2", [&](BtTaskFinishWithResult& data) noexcept {
                                         data.result.key = scene.N("Restart");
                                     })));
    const char* const objectKeys[] = {"Pawn", "Thing"};
    const char* const objectNames[] = {"O1", "O2"};
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(scene.AddChild(
            root, MakeNode<BtTaskSetKeyValueObject>(
                      scene, tree, objectNames[index], [&](BtTaskSetKeyValueObject& data) noexcept {
                          data.blackboardKey.selectedKeyName = scene.N("Thing");
                          data.baseClass = TypeIdOf<Actor>();
                          data.value.key = scene.N(objectKeys[index]);
                      })));
    }

    auto built = scene.Build(tree);
    REQUIRE(built);
    // W2(없음), W3·F2·O2(종류 다름).
    CHECK(logs.Count(LogLevel::Warning, KeyMissingTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, KeyKindTemplate) == 3);
    CHECK(logs.Count(LogLevel::Warning, KeyNoBoardTemplate) == 0);
    ExpectDescription(*built.Value(), "W1", "BtTaskWait: Key: Time s", __LINE__);
    ExpectDescription(*built.Value(), "W4", "BtTaskWait: 2.50 s +- 0.50 s", __LINE__);
    ExpectDescription(*built.Value(), "F1", "BtTaskFinishWithResult Key: Result", __LINE__);
    ExpectDescription(*built.Value(), "O1", "Setting Thing to Key: Pawn", __LINE__);

    // blackboard 없는 트리: 값 key는 Warning 뒤 기본값, 선택자는 Warning 뒤 무효다.
    const ObjectHandle bare = scene.Tree(2);
    const ObjectHandle bareRoot = scene.Node<BtSequence>(bare, "Root");
    REQUIRE(scene.SetRoot(bare, bareRoot));
    REQUIRE(scene.AddChild(bareRoot,
                           MakeNode<BtTaskWait>(scene, bare, "W5", [&](BtTaskWait& data) noexcept {
                               data.waitTime.key = scene.N("Time");
                           })));
    REQUIRE(scene.AddChild(
        bareRoot,
        MakeNode<BtTaskSetKeyValueInt>(scene, bare, "S1", [&](BtTaskSetKeyValueInt& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Count");
        })));
    REQUIRE(scene.Build(bare));
    CHECK(logs.Count(LogLevel::Warning, KeyNoBoardTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, SelectorNoBoardTemplate) == 1);
}

// --- SetKeyValue ---

// 8.5절: 11종 상수와 다른 key 값을 쓴다. key가 없으면 Failed, 쓰기 실패(종류 다름)는 Warning 뒤
// Failed다.
TEST(BtTaskSetKeyValue_Write) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    const char* const keyNames[] = {"Flag",  "Count",  "Speed",  "Result", "Tag",
                                    "Text",  "Place",  "Facing", "Target", "Kind",
                                    "Point", "Source", "Copy"};
    const BlackboardKeyKind kinds[] = {
        BlackboardKeyKind::Bool,   BlackboardKeyKind::Int,     BlackboardKeyKind::Float,
        BlackboardKeyKind::Enum,   BlackboardKeyKind::Name,    BlackboardKeyKind::String,
        BlackboardKeyKind::Vector, BlackboardKeyKind::Rotator, BlackboardKeyKind::Object,
        BlackboardKeyKind::Class,  BlackboardKeyKind::Struct,  BlackboardKeyKind::Int,
        BlackboardKeyKind::Int};
    BlackboardKeyType* types[13]{};
    for (usize index = 0; index < 13; ++index) {
        types[index] = AddBoardKey(scene, board, keyNames[index], kinds[index]);
        REQUIRE(types[index] != nullptr);
    }

    types[3]->enumType = TypeIdOf<BtNodeResult>();
    REQUIRE(
        types[10]->structDefault.Emplace<BtDecoratorLogic>(scene.env.types, scene.env.allocator));

    // Root(sequence) [S0..S10(상수), S11(Copy ← Source), End(latent)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    auto keyed = [&](BlackboardKeySelector& selector, usize index) noexcept {
        selector.selectedKeyName = scene.N(keyNames[index]);
    };
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueBool>(
                                     scene, tree, "S0", [&](BtTaskSetKeyValueBool& data) noexcept {
                                         keyed(data.blackboardKey, 0);
                                         data.value.defaultValue = true;
                                     })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueInt>(
                                     scene, tree, "S1", [&](BtTaskSetKeyValueInt& data) noexcept {
                                         keyed(data.blackboardKey, 1);
                                         data.value.defaultValue = 7;
                                     })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueFloat>(
                                     scene, tree, "S2", [&](BtTaskSetKeyValueFloat& data) noexcept {
                                         keyed(data.blackboardKey, 2);
                                         data.value.defaultValue = 1.5f;
                                     })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueEnum>(
                                     scene, tree, "S3", [&](BtTaskSetKeyValueEnum& data) noexcept {
                                         keyed(data.blackboardKey, 3);
                                         data.enumType = TypeIdOf<BtNodeResult>();
                                         data.value.defaultValue =
                                             static_cast<uint8>(BtNodeResult::Aborted);
                                     })));
    const Name hero = scene.N("Hero");
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueName>(
                                     scene, tree, "S4", [&](BtTaskSetKeyValueName& data) noexcept {
                                         keyed(data.blackboardKey, 4);
                                         data.value.defaultValue = hero;
                                     })));
    REQUIRE(
        scene.AddChild(root, MakeNode<BtTaskSetKeyValueString>(
                                 scene, tree, "S5", [&](BtTaskSetKeyValueString& data) noexcept {
                                     keyed(data.blackboardKey, 5);
                                     CHECK(data.value.defaultValue.TryAssign("hello"));
                                 })));
    REQUIRE(
        scene.AddChild(root, MakeNode<BtTaskSetKeyValueVector>(
                                 scene, tree, "S6", [&](BtTaskSetKeyValueVector& data) noexcept {
                                     keyed(data.blackboardKey, 6);
                                     data.value.defaultValue = Vec3d(1.0, 2.0, 3.0);
                                 })));
    REQUIRE(
        scene.AddChild(root, MakeNode<BtTaskSetKeyValueRotator>(
                                 scene, tree, "S7", [&](BtTaskSetKeyValueRotator& data) noexcept {
                                     keyed(data.blackboardKey, 7);
                                     data.value.defaultValue = Rotator<double>(10.0, 20.0, 30.0);
                                 })));
    REQUIRE(
        scene.AddChild(root, MakeNode<BtTaskSetKeyValueObject>(
                                 scene, tree, "S8", [&](BtTaskSetKeyValueObject& data) noexcept {
                                     keyed(data.blackboardKey, 8);
                                 })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueClass>(
                                     scene, tree, "S9", [&](BtTaskSetKeyValueClass& data) noexcept {
                                         keyed(data.blackboardKey, 9);
                                         data.value.defaultValue = TypeIdOf<Pawn>();
                                     })));
    REQUIRE(scene.AddChild(
        root, MakeNode<BtTaskSetKeyValueStruct>(
                  scene, tree, "S10", [&](BtTaskSetKeyValueStruct& data) noexcept {
                      keyed(data.blackboardKey, 10);
                      CHECK(data.value.defaultValue.Emplace<BtDecoratorLogic>(scene.env.types,
                                                                              scene.env.allocator));
                      BtDecoratorLogic* logic = data.value.defaultValue.Get<BtDecoratorLogic>();
                      if (logic != nullptr) {
                          logic->operation = BtDecoratorLogicOp::Or;
                          logic->number = 7;
                      }
                  })));
    REQUIRE(scene.AddChild(root, MakeNode<BtTaskSetKeyValueInt>(
                                     scene, tree, "S11", [&](BtTaskSetKeyValueInt& data) noexcept {
                                         keyed(data.blackboardKey, 12);
                                         data.value.key = scene.N("Source");
                                     })));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "End")));
    scene.control.For("End").result = BtNodeResult::InProgress;

    // Pick(selector) [Bad(없는 key), Wrong(Int 값을 Bool key에), Z(latent)]
    const ObjectHandle failing = scene.Tree(2);
    const ObjectHandle pick = scene.Node<BtSelector>(failing, "Pick");
    REQUIRE(scene.SetRoot(failing, pick));
    REQUIRE(scene.SetBoard(failing, board));
    REQUIRE(
        scene.AddChild(pick, MakeNode<BtTaskSetKeyValueInt>(
                                 scene, failing, "Bad", [&](BtTaskSetKeyValueInt& data) noexcept {
                                     data.blackboardKey.selectedKeyName = scene.N("Missing");
                                 })));
    REQUIRE(scene.AddChild(pick,
                           MakeNode<BtTaskSetKeyValueInt>(scene, failing, "Wrong",
                                                          [&](BtTaskSetKeyValueInt& data) noexcept {
                                                              keyed(data.blackboardKey, 0);
                                                          })));
    REQUIRE(scene.AddChild(pick, MakeTask(scene, failing, "Z")));
    scene.control.For("Z").result = BtNodeResult::InProgress;

    auto built = scene.Build(tree);
    REQUIRE(built);
    auto failingBuilt = scene.Build(failing);
    REQUIRE(failingBuilt);
    ExpectDescription(*built.Value(), "S1", "Setting Count to 7", __LINE__);
    ExpectDescription(*built.Value(), "S11", "Setting Copy to Key: Source", __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = BoardBrain(world, built.Value());
    REQUIRE(!brain.IsNull());
    auto actor = world.Current().With<BehaviorTreeComponent>(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
    REQUIRE(actor);
    REQUIRE(OnBoard(world, brain, [&](BlackboardComponent& value) noexcept {
        CHECK(value.SetValueAsInt(BlackboardKey{11}, 42));
        return value.SetValueAsObject(BlackboardKey{8}, actor.Value());
    }));
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "End") == 1; }));
    CHECK(OnBoard(world, brain, [&](BlackboardComponent& value) noexcept {
        CHECK(value.GetValueAsBool(BlackboardKey{0}));
        CHECK(value.GetValueAsInt(BlackboardKey{1}) == 7);
        CHECK(value.GetValueAsFloat(BlackboardKey{2}) == 1.5f);
        CHECK(value.GetValueAsEnum(BlackboardKey{3}) == static_cast<uint8>(BtNodeResult::Aborted));
        CHECK(value.GetValueAsName(BlackboardKey{4}) == hero);
        CHECK(value.GetValueAsString(BlackboardKey{5}) == StringView("hello"));
        CHECK(value.GetValueAsVector(BlackboardKey{6}) == Vec3d(1.0, 2.0, 3.0));
        CHECK(value.GetValueAsRotator(BlackboardKey{7}) == Rotator<double>(10.0, 20.0, 30.0));
        // Object 값은 상수가 없다(null을 쓴다 — UE와 같다).
        CHECK(value.GetValueAsObject(BlackboardKey{8}).IsNull());
        CHECK(value.GetValueAsClass(BlackboardKey{9}) == TypeIdOf<Pawn>());
        const BtDecoratorLogic* logic = value.GetValueAsStruct<BtDecoratorLogic>(BlackboardKey{10});
        CHECK(logic != nullptr && logic->operation == BtDecoratorLogicOp::Or && logic->number == 7);
        CHECK(value.GetValueAsInt(BlackboardKey{12}) == 42);
    }));
    CHECK(logs.Count(LogLevel::Warning, SetKeyFailedTemplate) == 0);

    scene.events.Clear();
    const ObjectHandle other = BoardBrain(world, failingBuilt.Value());
    REQUIRE(!other.IsNull());
    REQUIRE(world.StartTree(other, failingBuilt.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "Z") == 1; }));
    CHECK(logs.Count(LogLevel::Warning, SetKeyFailedTemplate) == 1);
    CHECK(OnBoard(world, other, [](BlackboardComponent& value) noexcept {
        CHECK(!value.GetValueAsBool(BlackboardKey{0}));
    }));
}

// --- blackboard decorator ---

// 8.4절: Basic·Arithmetic(Int·Enum 이름)·Text 조건과 설명, ResultChange 관찰은 결과가 바뀔 때
// 중단을 요청한다(Both는 자기 가지도 끊는다).
TEST(BtDecoratorBlackboard_Conditions) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "Flag", BlackboardKeyKind::Bool));
    REQUIRE(AddBoardKey(scene, board, "Count", BlackboardKeyKind::Int));
    REQUIRE(AddBoardKey(scene, board, "Text", BlackboardKeyKind::String));
    BlackboardKeyType* result = AddBoardKey(scene, board, "Result", BlackboardKeyKind::Enum);
    REQUIRE(result != nullptr);
    result->enumType = TypeIdOf<BtNodeResult>();

    // Root(selector) [A(DA Flag 있음, Both), B(DB Count > 3), C(DC Text에 "ell"),
    //                 D(DD Result == Aborted), E]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    const ObjectHandle flag = MakeNode<BtDecoratorBlackboard>(
        scene, tree, "DA", [&](BtDecoratorBlackboard& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Flag");
            data.flowAbortMode = BtFlowAbortMode::Both;
        });
    const ObjectHandle count = MakeNode<BtDecoratorBlackboard>(
        scene, tree, "DB", [&](BtDecoratorBlackboard& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Count");
            data.arithmeticOperation = ArithmeticKeyOperation::Greater;
            data.intValue = 3;
            data.flowAbortMode = BtFlowAbortMode::LowerPriority;
        });
    const ObjectHandle text = MakeNode<BtDecoratorBlackboard>(
        scene, tree, "DC", [&](BtDecoratorBlackboard& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Text");
            data.textOperation = TextKeyOperation::Contain;
            CHECK(data.stringValue.TryAssign("ell"));
            data.flowAbortMode = BtFlowAbortMode::LowerPriority;
        });
    const ObjectHandle named = MakeNode<BtDecoratorBlackboard>(
        scene, tree, "DD", [&](BtDecoratorBlackboard& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Result");
            CHECK(data.stringValue.TryAssign("Aborted"));
            data.flowAbortMode = BtFlowAbortMode::LowerPriority;
        });
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "A", flag)));
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "B", count)));
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "C", text)));
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "D", named)));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "E")));
    for (const char* name : {"A", "B", "C", "D", "E"}) {
        scene.control.For(name).result = BtNodeResult::InProgress;
    }

    auto built = scene.Build(tree);
    REQUIRE(built);
    ExpectDescription(*built.Value(), "DA", "BtDecoratorBlackboard: Flag is Is Set", __LINE__);
    ExpectDescription(*built.Value(), "DB", "BtDecoratorBlackboard: Count Is Greater Than 3",
                      __LINE__);
    ExpectDescription(*built.Value(), "DC", "BtDecoratorBlackboard: Text Contains [ell]", __LINE__);
    ExpectDescription(*built.Value(), "DD", "BtDecoratorBlackboard: Result Is Equal To Aborted",
                      __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = BoardBrain(world, built.Value());
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "E") == 1; }));

    auto change = [&](auto&& edit, StringView task, uint32 times) noexcept {
        CHECK(OnBoard(world, brain, edit));
        CHECK(world.RunUntil([&]() noexcept { return Executions(scene, task) == times; }));
    };
    change(
        [](BlackboardComponent& value) noexcept {
            return value.SetValueAsEnum(BlackboardKey{3},
                                        static_cast<uint8>(BtNodeResult::Aborted));
        },
        "D", 1);
    change(
        [](BlackboardComponent& value) noexcept {
            return value.SetValueAsString(BlackboardKey{2}, "hello");
        },
        "C", 1);
    change(
        [](BlackboardComponent& value) noexcept {
            return value.SetValueAsInt(BlackboardKey{1}, 5);
        },
        "B", 1);
    change(
        [](BlackboardComponent& value) noexcept {
            return value.SetValueAsBool(BlackboardKey{0}, true);
        },
        "A", 1);
    // Both: 자기 가지 조건이 거짓이 되면 A를 끊고 다음 참 가지 B로 간다.
    change(
        [](BlackboardComponent& value) noexcept {
            return value.SetValueAsBool(BlackboardKey{0}, false);
        },
        "B", 2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "E! Ex D! Dx C! Cx B! Bx A! Ax B!", __LINE__);

    // 멈추면 관찰을 푼다: 값이 바뀌어도 아무것도 하지 않는다.
    world.StopTree(brain);
    scene.events.Clear();
    CHECK(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsBool(BlackboardKey{0}, true);
    }));
    world.Frames(2);
    CHECK(scene.events.Count() == 0);
}

// 8.4절: ValueChange 관찰은 조건이 통과하는 값 바뀜마다 가지를 처음부터 다시 한다.
TEST(BtDecoratorBlackboard_ValueChange) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "Count", BlackboardKeyKind::Int));
    const BtBlackboardRestart modes[] = {BtBlackboardRestart::ValueChange,
                                         BtBlackboardRestart::ResultChange};
    SharedPtr<const BehaviorTreeTemplateSet> sets[2];
    for (uint64 index = 0; index < 2; ++index) {
        // Root(selector) [A(Count > 0, Self), B]
        const ObjectHandle tree = scene.Tree(index + 1);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.SetBoard(tree, board));
        const ObjectHandle decorator = MakeNode<BtDecoratorBlackboard>(
            scene, tree, "D", [&](BtDecoratorBlackboard& data) noexcept {
                data.blackboardKey.selectedKeyName = scene.N("Count");
                data.arithmeticOperation = ArithmeticKeyOperation::Greater;
                data.notifyObserver = modes[index];
                data.flowAbortMode = BtFlowAbortMode::Self;
            });
        REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "A", decorator)));
        REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
        auto built = scene.Build(tree);
        REQUIRE(built);
        sets[index] = Move(built.Value());
    }

    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    const char* const expected[] = {"A! Ax A!", "A!"};
    BtWorld world;
    REQUIRE(world.Start());
    for (usize index = 0; index < 2; ++index) {
        scene.events.Clear();
        const ObjectHandle brain = BoardBrain(world, sets[index]);
        REQUIRE(!brain.IsNull());
        REQUIRE(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
            return value.SetValueAsInt(BlackboardKey{0}, 1);
        }));
        REQUIRE(world.StartTree(brain, sets[index]));
        CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "A") == 1; }));
        CHECK(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
            return value.SetValueAsInt(BlackboardKey{0}, 2);
        }));
        world.Frames(3);
        ExpectTrace(scene.events, ExecuteBit | AbortBit, expected[index], __LINE__);
        world.StopTree(brain);
    }
}

// 8.4절: 두 key 값이 같은지(종류가 다르면 거짓), 두 key 모두 관찰한다.
TEST(BtDecoratorCompareEntries) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "First", BlackboardKeyKind::Int));
    REQUIRE(AddBoardKey(scene, board, "Second", BlackboardKeyKind::Int));
    REQUIRE(AddBoardKey(scene, board, "Speed", BlackboardKeyKind::Float));

    // Root(selector) [X(First == Second, LowerPriority), Y(First == Speed), Z]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    const ObjectHandle same = MakeNode<BtDecoratorCompareBlackboardEntries>(
        scene, tree, "DX", [&](BtDecoratorCompareBlackboardEntries& data) noexcept {
            data.blackboardKeyA.selectedKeyName = scene.N("First");
            data.blackboardKeyB.selectedKeyName = scene.N("Second");
            data.flowAbortMode = BtFlowAbortMode::LowerPriority;
        });
    const ObjectHandle mixed = MakeNode<BtDecoratorCompareBlackboardEntries>(
        scene, tree, "DY", [&](BtDecoratorCompareBlackboardEntries& data) noexcept {
            data.blackboardKeyA.selectedKeyName = scene.N("First");
            data.blackboardKeyB.selectedKeyName = scene.N("Speed");
            data.operation = BtBlackboardEntryComparison::NotEqual;
        });
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "X", same)));
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "Y", mixed)));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "Z")));
    for (const char* name : {"X", "Y", "Z"}) {
        scene.control.For(name).result = BtNodeResult::InProgress;
    }

    auto built = scene.Build(tree);
    REQUIRE(built);
    ExpectDescription(*built.Value(), "DX",
                      "BtDecoratorCompareBlackboardEntries: First and Second\ncontain EQUAL values",
                      __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = BoardBrain(world, built.Value());
    REQUIRE(!brain.IsNull());
    REQUIRE(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsInt(BlackboardKey{1}, 2);
    }));
    REQUIRE(world.StartTree(brain, built.Value()));
    // First 0 ≠ Second 2이고 Y는 종류가 달라 NotEqual도 거짓이다.
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "Z") == 1; }));
    // 두 번째 key 바뀜도 본다.
    CHECK(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsInt(BlackboardKey{1}, 0);
    }));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "X") == 1; }));
    // LowerPriority만이면 자기 가지는 끊지 않는다.
    CHECK(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsInt(BlackboardKey{0}, 3);
    }));
    world.Frames(2);
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "Z! Zx X!", __LINE__);
}

// --- 반복 ---

// 8.4절: 횟수(상수·key) 반복, timeout 있는 무한 반복, 범위 밖 횟수는 Warning 뒤 자른다.
TEST(BtDecoratorLoop_Counts) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "Count", BlackboardKeyKind::Int));
    // 트리마다 Root(sequence) [A(Loop), End(latent)]
    auto build = [&](uint64 id, auto&& configure) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        CHECK(scene.SetRoot(tree, root));
        CHECK(scene.SetBoard(tree, board));
        const ObjectHandle loop = MakeNode<BtDecoratorLoop>(scene, tree, "L", configure);
        CHECK(scene.AddChild(root, DecoratedTask(scene, tree, "A", loop)));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "End")));
        return scene.Build(tree);
    };
    auto constant = build(1, [](BtDecoratorLoop&) noexcept {});
    auto keyed =
        build(2, [&](BtDecoratorLoop& data) noexcept { data.numLoops.key = scene.N("Count"); });
    auto infinite = build(3, [](BtDecoratorLoop& data) noexcept {
        data.infiniteLoop = true;
        data.infiniteLoopTimeoutTime.defaultValue = LoopTimeout;
    });
    auto clamped = build(4, [](BtDecoratorLoop& data) noexcept { data.numLoops.defaultValue = 0; });
    REQUIRE(constant);
    REQUIRE(keyed);
    REQUIRE(infinite);
    REQUIRE(clamped);
    scene.control.For("End").result = BtNodeResult::InProgress;
    ExpectDescription(*constant.Value(), "L", "BtDecoratorLoop: 3 loops", __LINE__);
    ExpectDescription(*infinite.Value(), "L", "BtDecoratorLoop: loop for 0.10 seconds", __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    auto run = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set, int32 count) noexcept {
        scene.events.Clear();
        const ObjectHandle brain = BoardBrain(world, set);
        CHECK(!brain.IsNull());
        CHECK(OnBoard(world, brain, [count](BlackboardComponent& value) noexcept {
            return value.SetValueAsInt(BlackboardKey{0}, count);
        }));
        CHECK(world.StartTree(brain, set));
        CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "End") == 1; },
                             LoopRunFrames));
        world.StopTree(brain);
        return Executions(scene, "A");
    };
    CHECK(run(constant.Value(), 0) == 3);
    CHECK(run(keyed.Value(), 2) == 2);
    CHECK(logs.Count(LogLevel::Warning, LoopClampTemplate) == 0);
    CHECK(run(clamped.Value(), 0) == 1);
    CHECK(logs.Count(LogLevel::Warning, LoopClampTemplate) == 1);
    // key 값 300도 255로 잘린다.
    CHECK(run(keyed.Value(), 300) == LoopMaxCount);
    // 무한 반복은 탐색마다 한 번 다시 고르고 timeout(0.1초 = 6 frame) 뒤 멈춘다.
    const uint32 loops = run(infinite.Value(), 0);
    ExpectRange(static_cast<int>(loops), 6, 8, __LINE__);
}

// 8.4절: LoopUntil은 결과가 요구와 다르면 다시 하고(Aborted는 무시), ConditionalLoop는 조건이
// 참인 동안 다시 한다.
TEST(BtDecoratorLoopUntil_ConditionalLoop) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "Flag", BlackboardKeyKind::Bool));
    // Until: Root(sequence) [A(LoopUntil Succeeded), End]
    const ObjectHandle until = scene.Tree(1);
    const ObjectHandle untilRoot = scene.Node<BtSequence>(until, "Root");
    REQUIRE(scene.SetRoot(until, untilRoot));
    REQUIRE(scene.SetBoard(until, board));
    const ObjectHandle untilDecorator =
        MakeNode<BtDecoratorLoopUntil>(scene, until, "U", [](BtDecoratorLoopUntil&) noexcept {});
    REQUIRE(scene.AddChild(untilRoot, DecoratedTask(scene, until, "A", untilDecorator)));
    REQUIRE(scene.AddChild(untilRoot, MakeTask(scene, until, "End")));
    // While: Root(sequence) [C(ConditionalLoop Flag 있음), End]
    const ObjectHandle loop = scene.Tree(2);
    const ObjectHandle loopRoot = scene.Node<BtSequence>(loop, "Root");
    REQUIRE(scene.SetRoot(loop, loopRoot));
    REQUIRE(scene.SetBoard(loop, board));
    const ObjectHandle loopDecorator = MakeNode<BtDecoratorConditionalLoop>(
        scene, loop, "W", [&](BtDecoratorConditionalLoop& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Flag");
        });
    REQUIRE(scene.AddChild(loopRoot, DecoratedTask(scene, loop, "C", loopDecorator)));
    REQUIRE(scene.AddChild(loopRoot, MakeTask(scene, loop, "End")));
    auto untilBuilt = scene.Build(until);
    REQUIRE(untilBuilt);
    auto loopBuilt = scene.Build(loop);
    REQUIRE(loopBuilt);
    scene.control.For("End").result = BtNodeResult::InProgress;
    scene.control.For("A").result = BtNodeResult::Failed;

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle untilBrain = BoardBrain(world, untilBuilt.Value());
    REQUIRE(world.StartTree(untilBrain, untilBuilt.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "A") >= 3; }));
    CHECK(Executions(scene, "End") == 0);
    scene.control.For("A").result = BtNodeResult::Succeeded;
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "End") == 1; }));
    world.StopTree(untilBrain);

    scene.events.Clear();
    const ObjectHandle loopBrain = BoardBrain(world, loopBuilt.Value());
    REQUIRE(OnBoard(world, loopBrain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsBool(BlackboardKey{0}, true);
    }));
    REQUIRE(world.StartTree(loopBrain, loopBuilt.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "C") >= 3; }));
    CHECK(Executions(scene, "End") == 0);
    CHECK(OnBoard(world, loopBrain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsBool(BlackboardKey{0}, false);
    }));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "End") == 1; }));
}

// --- 시간 ---

// 8.4절: Cooldown은 끝난 뒤 시간 동안 잠근다. 중단 모드가 있으면 풀릴 때 Tick이 재평가를 요청한다.
TEST(BtDecoratorCooldown) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // 트리마다 Root(selector) [A(Cooldown), B]
    auto build = [&](uint64 id, float seconds, BtFlowAbortMode mode) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        CHECK(scene.SetRoot(tree, root));
        const ObjectHandle cooldown = MakeNode<BtDecoratorCooldown>(
            scene, tree, "K", [&](BtDecoratorCooldown& data) noexcept {
                data.coolDownTime.defaultValue = seconds;
                data.flowAbortMode = mode;
            });
        CHECK(scene.AddChild(root, DecoratedTask(scene, tree, "A", cooldown)));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "B")));
        return scene.Build(tree);
    };
    auto locked = build(1, CooldownSeconds, BtFlowAbortMode::None);
    auto restarting = build(2, ShortSeconds, BtFlowAbortMode::LowerPriority);
    REQUIRE(locked);
    REQUIRE(restarting);
    ExpectDescription(*locked.Value(), "K",
                      "BtDecoratorCooldown: lock for 0.50 s after execution and return Failed",
                      __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    // A는 곧 끝나고 0.5초 잠긴 동안 B가 돈다(끝난 task 뒤 다시 탐색은 다음 frame이라 B는 2
    // frame마다). 0.5초(30 frame)가 지나면 A가 다시 돈다.
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, locked.Value()));
    const int frames = FramesUntil(world, [&]() noexcept { return Executions(scene, "A") == 2; });
    ExpectRange(frames, 31, 34, __LINE__);
    ExpectRange(static_cast<int>(Executions(scene, "B")), 14, 17, __LINE__);
    world.StopTree(brain);

    // B가 latent로 돌면 탐색이 없어도 Tick이 풀림을 알아 B를 끊고 A를 다시 한다.
    scene.events.Clear();
    scene.control.For("B").result = BtNodeResult::InProgress;
    const ObjectHandle ticked = world.SpawnBrain();
    REQUIRE(world.StartTree(ticked, restarting.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "A") == 2; }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! B! Bx A!", __LINE__);
}

// 8.4절: TimeLimit은 limit 뒤 자기 가지를 끊고(Self), 다시 들어오면 새로 잰다.
TEST(BtDecoratorTimeLimit) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(TimeLimit 0.2초), B]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    const ObjectHandle limit =
        MakeNode<BtDecoratorTimeLimit>(scene, tree, "T", [](BtDecoratorTimeLimit& data) noexcept {
            data.timeLimit.defaultValue = ShortSeconds;
        });
    REQUIRE(scene.AddChild(root, DecoratedTask(scene, tree, "A", limit)));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    scene.control.For("A").result = BtNodeResult::InProgress;
    scene.control.For("B").result = BtNodeResult::InProgress;
    auto built = scene.Build(tree);
    REQUIRE(built);
    CHECK(RuntimeAbortMode(*built.Value(), "T") == BtFlowAbortMode::Self);
    ExpectDescription(*built.Value(), "T", "BtDecoratorTimeLimit: Failed after 0.20 s", __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    for (int round = 0; round < 2; ++round) {
        const int frames = FramesUntil(
            world, [&]() noexcept { return Executions(scene, "B") == uint32(round + 1); });
        ExpectRange(frames, 12, 14, __LINE__);
        world.RestartTree(brain);
    }

    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! Ax B! Bx A! Ax B!", __LINE__);
}

// --- 결과 바꿈·형식 ---

// 8.4절: ForceSuccess는 실패를 성공으로 바꾸고, IsBlackboardEntryOfClass는 key 객체의 형식을
// 보고 key 바뀜을 관찰한다.
TEST(BtDecoratorForceSuccess_IsEntryOfClass) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    REQUIRE(AddBoardKey(scene, board, "Target", BlackboardKeyKind::Object));
    // Root(sequence) [A(ForceSuccess, 실패), B]
    const ObjectHandle forced = scene.Tree(1);
    const ObjectHandle forcedRoot = scene.Node<BtSequence>(forced, "Root");
    REQUIRE(scene.SetRoot(forced, forcedRoot));
    REQUIRE(scene.AddChild(
        forcedRoot,
        DecoratedTask(scene, forced, "A",
                      MakeNode<BtDecoratorForceSuccess>(
                          scene, forced, "F", [](BtDecoratorForceSuccess&) noexcept {}))));
    REQUIRE(scene.AddChild(forcedRoot, MakeTask(scene, forced, "B")));
    // Root(selector) [X(Target이 Pawn, LowerPriority), Y]
    const ObjectHandle typed = scene.Tree(2);
    const ObjectHandle typedRoot = scene.Node<BtSelector>(typed, "Root");
    REQUIRE(scene.SetRoot(typed, typedRoot));
    REQUIRE(scene.SetBoard(typed, board));
    const ObjectHandle check = MakeNode<BtDecoratorIsBlackboardEntryOfClass>(
        scene, typed, "C", [&](BtDecoratorIsBlackboardEntryOfClass& data) noexcept {
            data.blackboardKey.selectedKeyName = scene.N("Target");
            data.testClass.defaultValue = TypeIdOf<Pawn>();
            data.flowAbortMode = BtFlowAbortMode::LowerPriority;
        });
    REQUIRE(scene.AddChild(typedRoot, DecoratedTask(scene, typed, "X", check)));
    REQUIRE(scene.AddChild(typedRoot, MakeTask(scene, typed, "Y")));
    scene.control.For("A").result = BtNodeResult::Failed;
    for (const char* name : {"B", "X", "Y"}) {
        scene.control.For(name).result = BtNodeResult::InProgress;
    }

    auto forcedBuilt = scene.Build(forced);
    REQUIRE(forcedBuilt);
    auto typedBuilt = scene.Build(typed);
    REQUIRE(typedBuilt);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, forcedBuilt.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "B") == 1; }));
    ExpectTrace(scene.events, ExecuteBit, "A! B!", __LINE__);

    scene.events.Clear();
    const ObjectHandle typedBrain = BoardBrain(world, typedBuilt.Value());
    REQUIRE(world.StartTree(typedBrain, typedBuilt.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "Y") == 1; }));
    // Actor는 Pawn이 아니다.
    auto actor = world.Current().SpawnActor<Actor>();
    REQUIRE(actor);
    CHECK(OnBoard(world, typedBrain, [&](BlackboardComponent& value) noexcept {
        return value.SetValueAsObject(BlackboardKey{0}, actor.Value());
    }));
    world.Frames(2);
    CHECK(Executions(scene, "X") == 0);
    auto pawn = world.Current().SpawnActor<Pawn>();
    REQUIRE(pawn);
    CHECK(OnBoard(world, typedBrain, [&](BlackboardComponent& value) noexcept {
        return value.SetValueAsObject(BlackboardKey{0}, pawn.Value());
    }));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "X") == 1; }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "Y! Yx X!", __LINE__);
}

// 8.3절: 노드가 허용하지 않는 중단 모드는 Warning 뒤 허용되는 모드로 고친다.
TEST(BtDecorator_AllowedAbortFix) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Root(selector) [A(TimeLimit None), B(Loop Both), C(Cooldown Both)]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(
        root, DecoratedTask(scene, tree, "A",
                            MakeNode<BtDecoratorTimeLimit>(
                                scene, tree, "T", [](BtDecoratorTimeLimit& data) noexcept {
                                    data.flowAbortMode = BtFlowAbortMode::None;
                                }))));
    REQUIRE(scene.AddChild(
        root, DecoratedTask(
                  scene, tree, "B",
                  MakeNode<BtDecoratorLoop>(scene, tree, "L", [](BtDecoratorLoop& data) noexcept {
                      data.flowAbortMode = BtFlowAbortMode::Both;
                  }))));
    REQUIRE(scene.AddChild(
        root, DecoratedTask(scene, tree, "C",
                            MakeNode<BtDecoratorCooldown>(
                                scene, tree, "K", [](BtDecoratorCooldown& data) noexcept {
                                    data.flowAbortMode = BtFlowAbortMode::Both;
                                }))));
    auto built = scene.Build(tree);
    REQUIRE(built);
    CHECK(logs.Count(LogLevel::Warning, AbortFixTemplate) == 3);
    CHECK(RuntimeAbortMode(*built.Value(), "T") == BtFlowAbortMode::Self);
    CHECK(RuntimeAbortMode(*built.Value(), "L") == BtFlowAbortMode::None);
    CHECK(RuntimeAbortMode(*built.Value(), "K") == BtFlowAbortMode::LowerPriority);
}

// --- task ---

// 8.5절: FinishWithResult는 상수·key 결과로 끝나고, Wait는 시간(편차는 seed 난수) 뒤 성공하며,
// WaitBlackboardTime은 key 시간을 쓴다.
TEST(BtTaskFinishWithResult_Wait) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    const ObjectHandle board = scene.Board(1);
    BlackboardKeyType* result = AddBoardKey(scene, board, "Result", BlackboardKeyKind::Enum);
    REQUIRE(result != nullptr);
    result->enumType = TypeIdOf<BtNodeResult>();
    REQUIRE(AddBoardKey(scene, board, "Time", BlackboardKeyKind::Float));

    // Root(selector) [Seq(sequence) [F1(상수 Succeeded), F2(key Result), X], Z]
    const ObjectHandle finish = scene.Tree(1);
    const ObjectHandle finishRoot = scene.Node<BtSelector>(finish, "Root");
    const ObjectHandle seq = scene.Node<BtSequence>(finish, "Seq");
    REQUIRE(scene.SetRoot(finish, finishRoot));
    REQUIRE(scene.SetBoard(finish, board));
    REQUIRE(scene.AddChild(finishRoot, seq));
    REQUIRE(scene.AddChild(seq, MakeNode<BtTaskFinishWithResult>(
                                    scene, finish, "F1", [](BtTaskFinishWithResult&) noexcept {})));
    REQUIRE(
        scene.AddChild(seq, MakeNode<BtTaskFinishWithResult>(
                                scene, finish, "F2", [&](BtTaskFinishWithResult& data) noexcept {
                                    data.result.key = scene.N("Result");
                                })));
    REQUIRE(scene.AddChild(seq, MakeTask(scene, finish, "X")));
    REQUIRE(scene.AddChild(finishRoot, MakeTask(scene, finish, "Z")));
    // 대기 트리마다 Root(sequence) [W, End]
    auto waiting = [&](uint64 id, ObjectHandle (*make)(ai_bt_test::TreeEnv&, ObjectHandle)) {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        CHECK(scene.SetRoot(tree, root));
        CHECK(scene.SetBoard(tree, board));
        CHECK(scene.AddChild(root, make(scene, tree)));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "End")));
        return scene.Build(tree);
    };
    auto fixed = waiting(2, [](ai_bt_test::TreeEnv& env, ObjectHandle tree) {
        return MakeNode<BtTaskWait>(env, tree, "W", [](BtTaskWait& data) noexcept {
            data.waitTime.defaultValue = WaitSeconds;
        });
    });
    auto deviated = waiting(3, [](ai_bt_test::TreeEnv& env, ObjectHandle tree) {
        return MakeNode<BtTaskWait>(env, tree, "W", [](BtTaskWait& data) noexcept {
            data.waitTime.defaultValue = WaitSeconds;
            data.randomDeviation.defaultValue = WaitDeviation;
        });
    });
    auto keyed = waiting(4, [](ai_bt_test::TreeEnv& env, ObjectHandle tree) {
        return MakeNode<BtTaskWaitBlackboardTime>(
            env, tree, "W", [&](BtTaskWaitBlackboardTime& data) noexcept {
                data.blackboardKey.selectedKeyName = env.N("Time");
            });
    });
    auto finishBuilt = scene.Build(finish);
    REQUIRE(finishBuilt);
    REQUIRE(fixed);
    REQUIRE(deviated);
    REQUIRE(keyed);
    scene.control.For("Z").result = BtNodeResult::InProgress;
    scene.control.For("End").result = BtNodeResult::InProgress;
    ExpectDescription(*finishBuilt.Value(), "F1", "BtTaskFinishWithResult Succeeded", __LINE__);
    ExpectDescription(*fixed.Value(), "W", "BtTaskWait: 0.25 s", __LINE__);
    ExpectDescription(*keyed.Value(), "W", "BtTaskWaitBlackboardTime: Key: Time s", __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = BoardBrain(world, finishBuilt.Value());
    REQUIRE(OnBoard(world, brain, [](BlackboardComponent& value) noexcept {
        return value.SetValueAsEnum(BlackboardKey{0}, static_cast<uint8>(BtNodeResult::Failed));
    }));
    REQUIRE(world.StartTree(brain, finishBuilt.Value()));
    CHECK(world.RunUntil([&]() noexcept { return Executions(scene, "Z") == 1; }));
    ExpectTrace(scene.events, ExecuteBit, "Z!", __LINE__);
    world.StopTree(brain);

    auto timed = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set, float seconds) noexcept {
        scene.events.Clear();
        const ObjectHandle waiter = BoardBrain(world, set);
        CHECK(OnBoard(world, waiter, [seconds](BlackboardComponent& value) noexcept {
            return value.SetValueAsFloat(BlackboardKey{1}, seconds);
        }));
        CHECK(world.StartTree(waiter, set));
        const int frames =
            FramesUntil(world, [&]() noexcept { return Executions(scene, "End") == 1; });
        world.StopTree(waiter);
        return frames;
    };
    // 0.25초 = 15 frame에 시작·끝 frame을 더한다. 0.1초는 float 누적(6 × 1/60 < 0.1)으로 한 frame
    // 늦을 수 있다.
    const int plain = timed(fixed.Value(), 0.0f);
    ExpectRange(plain, 15, 17, __LINE__);
    const int spread = timed(deviated.Value(), 0.0f);
    ExpectRange(spread, 9, 23, __LINE__);
    const int fromKey = timed(keyed.Value(), 0.1f);
    ExpectRange(fromKey, 7, 9, __LINE__);
}

} // namespace ai_bt_standard_node_tests_file

} // namespace rocks::test::ai_bt_run
