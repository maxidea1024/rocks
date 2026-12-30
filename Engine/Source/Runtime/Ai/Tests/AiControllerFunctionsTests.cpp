#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/AiControllerFunctions.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Object/NativeClass.h>

// AiController 함수 시험이다(Docs/Design/AiRuntime 6.7절·6.9절, CR31 AI2d2): UseBlackboard·
// InitializeBlackboard·RunBehaviorTree. 시험 공용 World·노드 도우미는 BehaviorTreeRunSupport.h다.
namespace rocks::test::ai_bt_run {

namespace ai_controller_functions_tests_file {

namespace {

constexpr const char* NullBlackboardTemplate =
    "UseBlackboard: trying to use NULL Blackboard asset. Ignoring";
constexpr const char* ForcingBlackboardTemplate =
    "UseBlackboard: requested blackboard {New} while already has {Current} instantiated. Forcing "
    "new BB.";
constexpr const char* ForeignBlackboardTemplate =
    "InitializeBlackboard: the blackboard component isn't owned by the controller";
constexpr const char* NullTreeTemplate = "RunBehaviorTree: Unable to run NULL behavior tree";
constexpr const char* SpawningTemplate = "RunBehaviorTree: spawning BehaviorTreeComponent..";

constexpr int32 KeptCount = 5;
// 반복 실행 확인에 기다리는 task 실행 수다.
constexpr uint32 LoopedExecutions = 3;

// OnUsingBlackboard 호출을 세는 AI Controller다.
class UsingCountAi final : public AiController {
    ROCKS_NATIVE_TYPE(UsingCountAi, AiController, 0x5e1a7b3c90d24f86ull, 0xa4c2e9170b3d5f68ull)

public:
    explicit UsingCountAi(Allocator& allocator) noexcept : AiController(allocator) {
    }

    void OnUsingBlackboard(ObjectHandle blackboard) noexcept override {
        ++usingCount;
        lastBlackboard = blackboard;
    }

    int32 usingCount = 0;
    ObjectHandle lastBlackboard;
};

Result<void> RegisterControllerTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<UsingCountAi>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

SharedPtr<const BlackboardLayout> LayoutOf(ai_bt_test::TreeEnv& scene,
                                           ObjectHandle board) noexcept {
    auto built = BuildBlackboardLayout(scene.registry, scene.access, board, scene.env.allocator);
    return built ? Move(built.Value()) : SharedPtr<const BlackboardLayout>();
}

int32 UsingCount(World& world, ObjectHandle ai) noexcept {
    auto count =
        world.With<UsingCountAi>(ai, [](UsingCountAi& value) noexcept { return value.usingCount; });
    return count ? count.Value() : -1;
}

ObjectHandle ControllerBlackboard(World& world, ObjectHandle ai) noexcept {
    auto board = world.With<AiController>(
        ai, [](AiController& value) noexcept { return value.Blackboard(); });
    return board ? board.Value() : ObjectHandle();
}

ObjectHandle ControllerBrain(World& world, ObjectHandle ai) noexcept {
    auto brain =
        world.With<AiController>(ai, [](AiController& value) noexcept { return value.Brain(); });
    return brain ? brain.Value() : ObjectHandle();
}

bool PossessPawn(World& world, ObjectHandle ai, ObjectHandle pawn) noexcept {
    return world
        .With<Controller>(ai, [&](Controller& value) noexcept { return value.Possess(pawn); })
        .IsOk();
}

} // namespace

// 6.7절: UseBlackboard — null 사본 Info·오류, 없으면 만든다(SelfActor = Pawn, OnUsingBlackboard),
// 같은 에셋은 값 유지, 다른 에셋은 Info 뒤 다시 초기화, 남의 blackboard는 InvalidArgument.
TEST(AiController_UseBlackboard) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle guard = scene.Board(1);
    const ObjectHandle other = scene.Board(2);
    REQUIRE(scene.AddKey(guard, BlackboardData::SelfKeyName, BlackboardKeyKind::Object));
    REQUIRE(scene.AddKey(guard, "Count", BlackboardKeyKind::Int));
    REQUIRE(scene.AddKey(other, "Count", BlackboardKeyKind::Int));
    const SharedPtr<const BlackboardLayout> guardLayout = LayoutOf(scene, guard);
    const SharedPtr<const BlackboardLayout> otherLayout = LayoutOf(scene, other);
    REQUIRE(guardLayout && otherLayout);
    const Name self = scene.N(BlackboardData::SelfKeyName);
    const Name count = scene.N("Count");

    BtWorld world;
    world.config.registerTypes = &RegisterControllerTestTypes;
    REQUIRE(world.Start());
    World& current = world.Current();
    auto ai = current.SpawnActor<UsingCountAi>();
    auto pawn = current.SpawnActor<Pawn>();
    REQUIRE(ai && pawn);
    REQUIRE(PossessPawn(current, ai.Value(), pawn.Value()));

    auto none = UseBlackboard(current, ai.Value(), SharedPtr<const BlackboardLayout>());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Info, NullBlackboardTemplate) == 1);
    CHECK(current.FindComponent<BlackboardComponent>(ai.Value()).IsNull());

    // 없으면 만들고 SelfActor를 Pawn으로 한다.
    auto used = UseBlackboard(current, ai.Value(), guardLayout);
    REQUIRE(used);
    const ObjectHandle board = used.Value();
    CHECK(current.FindComponent<BlackboardComponent>(ai.Value()) == board);
    CHECK(ControllerBlackboard(current, ai.Value()) == board);
    CHECK(UsingCount(current, ai.Value()) == 1);
    CHECK(current.With<BlackboardComponent>(board, [&](BlackboardComponent& value) noexcept {
        CHECK(value.Layout().Get() == guardLayout.Get());
        CHECK(value.GetValueAsObject(self) == pawn.Value());
        CHECK(value.SetValueAsInt(count, KeptCount));
    }));

    // 같은 에셋은 그대로 둔다(값 유지, 알림 없음).
    auto same = UseBlackboard(current, ai.Value(), guardLayout);
    CHECK(same && same.Value() == board);
    CHECK(UsingCount(current, ai.Value()) == 1);
    CHECK(logs.Count(LogLevel::Info, ForcingBlackboardTemplate) == 0);
    CHECK(current.With<BlackboardComponent>(board, [&](BlackboardComponent& value) noexcept {
        CHECK(value.GetValueAsInt(count) == KeptCount);
    }));

    // 다른 에셋은 Info 뒤 다시 초기화한다.
    auto forced = UseBlackboard(current, ai.Value(), otherLayout);
    CHECK(forced && forced.Value() == board);
    CHECK(logs.Count(LogLevel::Info, ForcingBlackboardTemplate) == 1);
    CHECK(UsingCount(current, ai.Value()) == 2);
    CHECK(current.With<BlackboardComponent>(board, [&](BlackboardComponent& value) noexcept {
        CHECK(value.Layout().Get() == otherLayout.Get());
        CHECK(value.GetValueAsInt(count) == 0);
    }));

    // 남의 blackboard는 초기화·지정하지 않는다.
    auto stranger = current.SpawnActor<Actor>();
    REQUIRE(stranger);
    auto foreignBoard = current.AddComponent<BlackboardComponent>(stranger.Value());
    REQUIRE(foreignBoard);
    auto foreign = InitializeBlackboard(current, ai.Value(), foreignBoard.Value(), guardLayout);
    CHECK(!foreign && foreign.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, ForeignBlackboardTemplate) == 1);
    auto assigned = current.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
        return value.SetBlackboard(foreignBoard.Value());
    });
    CHECK(!assigned && assigned.Error() == ErrorCode::InvalidArgument);
    CHECK(ControllerBlackboard(current, ai.Value()) == board);
    CHECK(UsingCount(current, ai.Value()) == 2);
}

// 6.7절: RunBehaviorTree — null 묶음 Warning·오류, BT component를 만들어 brain으로 두고(Info) 트리
// blackboard를 쓴다(서로 알림, SelfActor), 반복 실행, 같은 트리는 그대로 돈다.
TEST(AiController_RunBehaviorTree) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Guard: Root(sequence) [A], blackboard GuardBoard(SelfActor)
    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, BlackboardData::SelfKeyName, BlackboardKeyKind::Object));
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "A")));
    REQUIRE(scene.SetBoard(tree, board));
    auto built = scene.Build(tree);
    REQUIRE(built);
    const Name self = scene.N(BlackboardData::SelfKeyName);

    BtWorld world;
    REQUIRE(world.Start());
    World& current = world.Current();
    auto ai = current.SpawnActor<AiController>();
    auto pawn = current.SpawnActor<Pawn>();
    REQUIRE(ai && pawn);
    REQUIRE(PossessPawn(current, ai.Value(), pawn.Value()));

    auto none = RunBehaviorTree(current, ai.Value(), SharedPtr<const BehaviorTreeTemplateSet>());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Warning, NullTreeTemplate) == 1);

    REQUIRE(RunBehaviorTree(current, ai.Value(), built.Value()));
    CHECK(logs.Count(LogLevel::Info, SpawningTemplate) == 1);
    const ObjectHandle brain = ControllerBrain(current, ai.Value());
    const ObjectHandle blackboard = ControllerBlackboard(current, ai.Value());
    REQUIRE(!brain.IsNull() && !blackboard.IsNull());
    CHECK(current.FindComponent<BehaviorTreeComponent>(ai.Value()) == brain);
    CHECK(world.Started(brain));
    CHECK(world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
        CHECK(value.Blackboard() == blackboard);
        CHECK(value.CurrentTemplates().Get() == built.Value().Get());
    }));
    CHECK(current.With<BlackboardComponent>(blackboard, [&](BlackboardComponent& value) noexcept {
        CHECK(value.Brain() == brain);
        CHECK(value.Layout()->Asset() == board);
        CHECK(value.GetValueAsObject(self) == pawn.Value());
    }));

    // 반복 실행한다.
    CHECK(world.RunUntil([&]() noexcept {
        return scene.events.CountOf("A", ai_fixture::TestEventKind::Execute) >= LoopedExecutions;
    }));

    // 같은 트리를 다시 부르면 그대로 돈다(새 component 없음).
    REQUIRE(RunBehaviorTree(current, ai.Value(), built.Value()));
    CHECK(logs.Count(LogLevel::Info, SpawningTemplate) == 1);
    CHECK(ControllerBrain(current, ai.Value()) == brain);
    CHECK(world.Started(brain));
}

} // namespace ai_controller_functions_tests_file

} // namespace rocks::test::ai_bt_run
