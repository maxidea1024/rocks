#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/AiControllerFunctions.h>
#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskGameplayTaskBase.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveDirectlyToward.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveDirectlyToward.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveTo.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveTo.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Tasks/AiTaskMoveTo.h>
#include <AiTestFixtures/TestGameplayTask.generated.h>
#include <AiTestFixtures/TestGameplayTask.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include <string.h>

// AI4b1 시험이다(Docs/Design/AiRuntime 8.15절): behavior tree가 AI task owner가 되는 표·알림,
// GameplayTaskBase의 기다림·중단, MoveTo·MoveDirectlyToward의 위치·Actor 이동과 실패, key 관찰과
// 중단·멈춤, AI 설정. navmesh는 평평한 바닥이고 물리가 없어 Floating 이동은 받은 속도로 움직인다.
namespace rocks::test::ai_bt_run {

namespace bt_move_node_tests_file {

constexpr float MoveAgentRadius = 34.0f;
constexpr float MoveAgentHalfHeight = 88.0f;
// 느린 이동(cm/s)이다 — 중간 상태를 보는 동안 목표에 닿지 않게.
constexpr double MoveSlowSpeed = 600.0;
constexpr int MoveFrameLimit = 600;
// 이동이 시작되기를 기다리는 frame이다.
constexpr int MoveStartFrames = 3;
constexpr double MoveFloorHalf = 1000.0;
constexpr double MoveSlabHalfZ = 10.0;
const Vec3d MoveVolumeScale(12.0, 12.0, 3.0);
// 시험 줄(y — tile 다각형 변을 피한다)과 navmesh 밖 높이다.
constexpr double MoveLineY = -137.3;
constexpr double MoveOffNavmeshHeight = 5000.0;
// 관찰 허용 오차 안쪽 이동(cm)이다(기본 허용 오차 4.75cm).
constexpr double MoveSmallShift = 2.0;
// 시험 AI 설정 값이다.
constexpr double SettingsRadius = 50.0;

constexpr const char* MissingControllerTemplate =
    "Behavior tree ({Asset}) task ({Node}) failed since AI controller is missing";
constexpr const char* EmptyActorTemplate =
    "Behavior tree ({Asset}) task ({Node}) tried to go to actor while blackboard key ({Key}) was "
    "empty";
constexpr const char* MovingAgainTemplate =
    "Behavior tree ({Asset}) task ({Node}) blackboard value for goal has changed; moving again";
constexpr const char* NoControllerTaskTemplate =
    "Behavior tree task ({Node}) can't create an AI task without an AI controller";
constexpr const char* ReadyTemplate =
    "{Node} is ready to execute gameplay task: {Task}, finish {How}";
constexpr const char* SettingsRejectedTemplate =
    "AI settings rejected: acceptanceRadius must be finite and not negative";

double MoveDistance2D(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
}

// BehaviorTree 범주 로그 template을 수준별로 센다.
class MoveNodeLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 256;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != StringView("BehaviorTree") || count >= MaxRecords) {
            return Result<void>::Success();
        }

        levels[count] = event.level;
        const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                ? event.messageTemplate.ByteCount()
                                : TextBytes - 1;
        memcpy(templates[count], event.messageTemplate.Data(), bytes);
        templates[count][bytes] = 0;
        ++count;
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

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다.
struct MoveNodeLogs {
    MoveNodeLogs() noexcept : logs(allocator, MakeConfig()) {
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
    MoveNodeLogCapture capture;
    LogSystem logs;
    LogInstallScope installed{logs};
};

class MoveNodeTestMovement final : public FloatingPawnMovement {
    ROCKS_NATIVE_TYPE(MoveNodeTestMovement, FloatingPawnMovement, 0x5b81c3e7a20d94f6ull,
                      0x1e47a9c3d62b0f85ull)

public:
    explicit MoveNodeTestMovement(Allocator& allocator) noexcept : FloatingPawnMovement(allocator) {
    }
};

class MoveNodeTestPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(MoveNodeTestPawn, Pawn, 0xa93d0e6b47c1f528ull, 0x6c2f8b1d05e3a974ull)

public:
    explicit MoveNodeTestPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<CapsuleComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        auto sized =
            GetWorld().With<CapsuleComponent>(root.Value(), [](CapsuleComponent& capsule) noexcept {
                return capsule.SetCapsuleSize(MoveAgentRadius, MoveAgentHalfHeight);
            });
        if (!sized) {
            return sized;
        }

        if (auto set = SetRootComponent(root.Value()); !set) {
            return set;
        }

        auto movement = GetWorld().AddComponent<MoveNodeTestMovement>(Handle());
        if (!movement) {
            return Result<void>::Failure(movement.Error());
        }

        return GetWorld().With<MoveNodeTestMovement>(
            movement.Value(),
            [](MoveNodeTestMovement& value) noexcept { return value.SetMaxSpeed(MoveSlowSpeed); });
    }
};

template <class T>
Result<void> RegisterMoveNodeTestType(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterMoveNodeTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterMoveNodeTestType<MoveNodeTestMovement>(types);
    if (registered) {
        registered = RegisterMoveNodeTestType<MoveNodeTestPawn>(types);
    }

    return registered;
}

// navigation subsystem과 시험 Pawn 타입이 있는 Engine이다.
struct MoveFixture {
    MoveFixture() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        subsystems[0] = NavigationWorldSubsystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterMoveNodeTestTypes;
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

    ~MoveFixture() {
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

    template <class Predicate>
    bool RunUntil(Predicate&& done, int limit = MoveFrameLimit) noexcept {
        for (int frame = 0; frame < limit; ++frame) {
            if (done()) {
                return true;
            }

            Frames(1);
        }

        return done();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 바닥 상자와 경계 volume을 두고 짓는다.
bool BuildMoveFloor(World& world) noexcept {
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    auto floor = world.SpawnActor<Actor>();
    if (navigation == nullptr || !floor) {
        return false;
    }

    auto box = world.AddComponent<BoxComponent>(floor.Value());
    if (!box) {
        return false;
    }

    auto placed = world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(MoveFloorHalf, MoveFloorHalf, MoveSlabHalfZ)).IsOk() &&
               value.SetRelativeLocation(Vec3d(0.0, 0.0, -MoveSlabHalfZ)).IsOk();
    });
    auto rooted = world.With<Actor>(floor.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(box.Value()).IsOk();
    });
    auto volume = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), MoveVolumeScale)));
    return placed && placed.Value() && rooted && rooted.Value() && volume &&
           navigation->Rebuild().IsOk();
}

struct MoveAgent {
    ObjectHandle ai;
    ObjectHandle pawn;
    ObjectHandle movement;
    ObjectHandle pathFollowing;
    ObjectHandle tasks;
};

// feet에 선 Pawn을 AiController가 Possess한 한 벌이다(brain은 RunBehaviorTree가 만든다).
MoveAgent SpawnMoveAgent(World& world, const Vec3d& feet) noexcept {
    MoveAgent agent;
    auto ai = world.SpawnActor<AiController>();
    const Vec3d at = feet + Vec3d(0.0, 0.0, static_cast<double>(MoveAgentHalfHeight));
    auto pawn = world.SpawnActor<MoveNodeTestPawn>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    if (!ai || !pawn) {
        return agent;
    }

    auto possessed = world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(pawn.Value()); });
    if (!possessed) {
        return agent;
    }

    auto movement = world.With<Pawn>(
        pawn.Value(), [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    auto handles = world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        return MoveAgent{{}, {}, {}, value.PathFollowingHandle(), value.TasksComponent()};
    });
    agent.ai = ai.Value();
    agent.pawn = pawn.Value();
    agent.movement = movement ? movement.Value() : ObjectHandle{};
    if (handles) {
        agent.pathFollowing = handles.Value().pathFollowing;
        agent.tasks = handles.Value().tasks;
    }

    return agent;
}

Vec3d AgentFeet(World& world, const MoveAgent& agent) noexcept {
    auto feet = world.With<NavMovementComponent>(
        agent.movement, [](NavMovementComponent& value) noexcept { return value.FeetLocation(); });
    return feet && feet.Value().HasValue() ? feet.Value().Value() : Vec3d();
}

PathFollowingStatus AgentStatus(World& world, const MoveAgent& agent) noexcept {
    auto status = world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept { return value.Status(); });
    return status ? status.Value() : PathFollowingStatus::Idle;
}

// agent의 gameplay task 대기열 첫 task다(없으면 null).
SharedPtr<GameplayTask> QueuedTask(World& world, const MoveAgent& agent) noexcept {
    auto task =
        world.With<GameplayTasksComponent>(agent.tasks, [](GameplayTasksComponent& value) noexcept {
            const Span<const SharedPtr<GameplayTask>> queue = value.PriorityQueue();
            return queue.Size() != 0 ? queue[0] : SharedPtr<GameplayTask>();
        });
    return task ? Move(task.Value()) : SharedPtr<GameplayTask>();
}

usize QueueSize(World& world, const MoveAgent& agent) noexcept {
    auto size =
        world.With<GameplayTasksComponent>(agent.tasks, [](GameplayTasksComponent& value) noexcept {
            return value.PriorityQueue().Size();
        });
    return size ? size.Value() : 0;
}

ObjectHandle BrainOf(World& world, const MoveAgent& agent) noexcept {
    auto brain = world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { return value.Brain(); });
    return brain ? brain.Value() : ObjectHandle{};
}

usize TaskEntries(World& world, ObjectHandle brain) noexcept {
    auto count =
        world.With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
            return value.GameplayTaskEntryCount();
        });
    return count ? count.Value() : NumericLimits<usize>::Max();
}

// 트리 blackboard로 controller blackboard를 쓰고 values를 넣은 뒤 트리를 돌린다(brain을
// 돌려준다).
template <class Fill>
ObjectHandle RunMoveTree(World& world, const MoveAgent& agent,
                         const SharedPtr<const BehaviorTreeTemplateSet>& set,
                         Fill&& fill) noexcept {
    auto board = UseBlackboard(world, agent.ai, set->Template(0)->Blackboard());
    if (!board) {
        return {};
    }

    auto filled = world.With<BlackboardComponent>(board.Value(), Forward<Fill>(fill));
    if (!filled || !RunBehaviorTree(world, agent.ai, set)) {
        return {};
    }

    return BrainOf(world, agent);
}

ObjectHandle SpawnMarker(World& world, const Vec3d& at) noexcept {
    auto marker = world.SpawnActor<Actor>();
    if (!marker) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(marker.Value());
    if (!root) {
        return {};
    }

    auto placed = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(at);
    });
    auto rooted = world.With<Actor>(marker.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(root.Value()).IsOk();
    });
    return placed && rooted && rooted.Value() ? marker.Value() : ObjectHandle{};
}

// 이동 트리 board: Goal(Vector, 0), Target(Object Actor, 1).
ObjectHandle MoveBoard(ai_bt_test::TreeEnv& scene) noexcept {
    const ObjectHandle board = scene.Board(1);
    if (!scene.AddKey(board, "Goal", BlackboardKeyKind::Vector) ||
        !scene.AddKey(board, "Target", BlackboardKeyKind::Object)) {
        return {};
    }

    BlackboardData* data = scene.Get<BlackboardData>(board);
    data->keys[data->keys.Size() - 1].keyType.baseClass = TypeIdOf<Actor>();
    return board;
}

// Root(selectorRoot면 selector, 아니면 sequence) [Move(T), Next(시험 task, 끝나지 않음)] 트리를
// 만든다. configure가 Move 값을 정한다.
template <class T, class Configure>
Result<SharedPtr<const BehaviorTreeTemplateSet>>
BuildMoveTree(ai_bt_test::TreeEnv& scene, ObjectHandle board, uint64 id, bool selectorRoot,
              Configure&& configure) noexcept {
    const ObjectHandle tree = scene.Tree(id);
    const ObjectHandle root =
        selectorRoot ? scene.Node<BtSelector>(tree, "Root") : scene.Node<BtSequence>(tree, "Root");
    const ObjectHandle move = scene.Node<T>(tree, "Move");
    if (T* data = scene.Get<T>(move); data != nullptr) {
        configure(*data);
    }

    if (!scene.SetRoot(tree, root) || !scene.SetBoard(tree, board) || !scene.AddChild(root, move) ||
        !scene.AddChild(root, MakeTask(scene, tree, "Next"))) {
        return Result<SharedPtr<const BehaviorTreeTemplateSet>>::Failure(
            ErrorCode::InvalidArgument);
    }

    return scene.Build(tree);
}

uint32 Ran(const ai_bt_test::TreeEnv& scene, StringView name) noexcept {
    return scene.events.CountOf(name, ai_fixture::TestEventKind::Execute);
}

// 실행 노드 name의 정적 설명이 expected인가.
bool DescriptionIs(const BehaviorTreeTemplateSet& set, StringView name,
                   StringView expected) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    return node != nullptr && node->StaticDescription(text).IsOk() && text.View() == expected;
}

// 돌리는 트리 task name의 상태다(없으면 Inactive).
BtTaskStatus NodeStatus(World& world, ObjectHandle brain, StringView name) noexcept {
    auto status =
        world.With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
            const BehaviorTreeTemplate* tree = value.RootTemplate();
            const BtRuntimeNode* node = tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
            return node != nullptr && node->Kind() == BtRuntimeNodeKind::Task
                       ? value.TaskStatus(*static_cast<const BtRuntimeTask*>(node))
                       : BtTaskStatus::Inactive;
        });
    return status ? status.Value() : BtTaskStatus::Inactive;
}

void StopBrain(World& world, ObjectHandle brain) noexcept {
    CHECK(world.With<BehaviorTreeComponent>(
        brain, [](BehaviorTreeComponent& value) noexcept { value.StopTree(); }));
}

bool SetGoal(World& world, const MoveAgent& agent, const Vec3d& goal) noexcept {
    auto board = world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { return value.Blackboard(); });
    if (!board) {
        return false;
    }

    auto set =
        world.With<BlackboardComponent>(board.Value(), [&](BlackboardComponent& value) noexcept {
            return value.SetValueAsVector(BlackboardKey{0}, goal);
        });
    return static_cast<bool>(set);
}

void ClaimMovement(World& world, const MoveAgent& agent, bool claim) noexcept {
    CHECK(world.With<AiController>(agent.ai, [claim](AiController& value) noexcept {
        if (claim) {
            value.ClaimTaskResource(AiResourceMovement);
        } else {
            value.UnclaimTaskResource(AiResourceMovement);
        }
    }));
}

Name BehaviorName(World& world) noexcept {
    NamePool* names = world.Objects().Names();
    auto name = names != nullptr ? names->TryIntern("Behavior")
                                 : Result<Name>::Failure(ErrorCode::NotReady);
    return name ? name.Value() : Name{};
}

// controller 없이 actor에 brain·blackboard를 붙여 트리를 돌린다.
ObjectHandle RunWithoutController(World& world,
                                  const SharedPtr<const BehaviorTreeTemplateSet>& set) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor || !world.AddComponent<BlackboardComponent>(actor.Value())) {
        return {};
    }

    auto brain = world.AddComponent<BehaviorTreeComponent>(actor.Value());
    if (!brain) {
        return {};
    }

    const ObjectHandle board = world.FindComponent<BlackboardComponent>(actor.Value());
    auto initialized =
        world.With<BlackboardComponent>(board, [&](BlackboardComponent& value) noexcept {
            return value.InitializeBlackboard(set->Template(0)->Blackboard());
        });
    auto started = world.With<BehaviorTreeComponent>(
        brain.Value(), [&](BehaviorTreeComponent& value) noexcept { return value.StartTree(set); });
    return initialized && started ? brain.Value() : ObjectHandle{};
}

// 8.12·8.10절: 위치 이동 — task는 brain이 owner·AutonomousAi·"Behavior"·Movement와 Logic
// 필요이고 표 항목 하나, 도착하면 성공해 다음 task로 가고 표·대기열이 빈다. 이미 도착은 바로
// 성공, navmesh 밖 목표는 실패, MoveDirectlyToward는 경로 찾기 없이 간다.
TEST(BtTaskMoveTo_Location) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto toGoal = [&](auto& data) noexcept {
        data.blackboardKey.selectedKeyName = scene.N("Goal");
    };
    auto moveTree = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, toGoal);
    auto directTree = BuildMoveTree<BtTaskMoveDirectlyToward>(scene, board, 2, false, toGoal);
    auto failTree = BuildMoveTree<BtTaskMoveTo>(scene, board, 3, true, toGoal);
    REQUIRE(moveTree);
    REQUIRE(directTree);
    REQUIRE(failTree);
    scene.control.For("Next").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*moveTree.Value(), "Move", "BtTaskMoveTo: Goal"));
    CHECK(DescriptionIs(*directTree.Value(), "Move", "BtTaskMoveDirectlyToward: Goal"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d end(300.0, MoveLineY, 0.0);
    auto fillGoal = [](const Vec3d& goal) noexcept {
        return [goal](BlackboardComponent& value) noexcept {
            return value.SetValueAsVector(BlackboardKey{0}, goal);
        };
    };

    // 위치 이동.
    const MoveAgent agent = SpawnMoveAgent(world, start);
    REQUIRE(!agent.tasks.IsNull());
    const ObjectHandle brain = RunMoveTree(world, agent, moveTree.Value(), fillGoal(end));
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    CHECK(task->Owner() == brain);
    CHECK(task->Priority() == AiTaskPriority::AutonomousAi);
    CHECK(task->InstanceName() == BehaviorName(world));
    CHECK(task->RequiredResources() ==
          GameplayResourceSet::Of(AiResourceMovement).AddId(AiResourceLogic));
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequest().usePathfinding);
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequest().goalLocation.HasValue());
    CHECK(TaskEntries(world, brain) == 1);
    CHECK(AgentStatus(world, agent) == PathFollowingStatus::Moving);
    CHECK(NodeStatus(world, brain, "Move") == BtTaskStatus::Active);
    task.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, agent), end) < MoveAgentRadius * 2.0);
    CHECK(TaskEntries(world, brain) == 0);
    CHECK(QueueSize(world, agent) == 0);

    // 이미 도착.
    scene.events.Clear();
    const MoveAgent atGoal = SpawnMoveAgent(world, start);
    const ObjectHandle atGoalBrain = RunMoveTree(world, atGoal, moveTree.Value(), fillGoal(start));
    REQUIRE(!atGoalBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(TaskEntries(world, atGoalBrain) == 0);
    CHECK(QueueSize(world, atGoal) == 0);

    // navmesh 밖 목표는 실패한다(selector가 다음 task로 간다).
    scene.events.Clear();
    const MoveAgent unreachable = SpawnMoveAgent(world, start);
    const ObjectHandle failBrain = RunMoveTree(world, unreachable, failTree.Value(),
                                               fillGoal(Vec3d(end.x, end.y, MoveOffNavmeshHeight)));
    REQUIRE(!failBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(TaskEntries(world, failBrain) == 0);
    CHECK(AgentStatus(world, unreachable) == PathFollowingStatus::Idle);

    // 경로 찾기 없이 곧장 간다.
    scene.events.Clear();
    const MoveAgent direct = SpawnMoveAgent(world, start);
    const ObjectHandle directBrain = RunMoveTree(world, direct, directTree.Value(), fillGoal(end));
    REQUIRE(!directBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> directTask = QueuedTask(world, direct);
    REQUIRE(directTask);
    CHECK(!static_cast<AiTaskMoveTo&>(*directTask).MoveRequest().usePathfinding);
    directTask.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, direct), end) < MoveAgentRadius * 2.0);
}

// 8.12절: Actor 목표 — trackMovingGoal이면 Actor 요청, 아니면 그 위치. 빈 key는 Warning 뒤 실패,
// controller가 없으면 Error 뒤 실패.
TEST(BtTaskMoveTo_Actor) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto toTarget = [&](BtTaskMoveTo& data) noexcept {
        data.blackboardKey.selectedKeyName = scene.N("Target");
    };
    // 성공하면 Next로(sequence), 실패하면 Next로(selector).
    auto tracked = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, toTarget);
    auto fixed = BuildMoveTree<BtTaskMoveTo>(scene, board, 2, false, [&](BtTaskMoveTo& data) {
        toTarget(data);
        data.trackMovingGoal.defaultValue = false;
    });
    auto fallback = BuildMoveTree<BtTaskMoveTo>(scene, board, 3, true, toTarget);
    REQUIRE(tracked);
    REQUIRE(fixed);
    REQUIRE(fallback);
    scene.control.For("Next").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*tracked.Value(), "Move", "BtTaskMoveTo: Target"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d end(300.0, MoveLineY, 0.0);
    const ObjectHandle marker = SpawnMarker(world, end);
    REQUIRE(!marker.IsNull());
    auto fillTarget = [](ObjectHandle target) noexcept {
        return [target](BlackboardComponent& value) noexcept {
            return value.SetValueAsObject(BlackboardKey{1}, target);
        };
    };

    const MoveAgent follower = SpawnMoveAgent(world, start);
    const ObjectHandle followBrain =
        RunMoveTree(world, follower, tracked.Value(), fillTarget(marker));
    REQUIRE(!followBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, follower);
    REQUIRE(task);
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequest().goalActor == marker);
    task.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, follower), end) < MoveAgentRadius * 3.0);

    scene.events.Clear();
    const MoveAgent placed = SpawnMoveAgent(world, start);
    const ObjectHandle placedBrain = RunMoveTree(world, placed, fixed.Value(), fillTarget(marker));
    REQUIRE(!placedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> placedTask = QueuedTask(world, placed);
    REQUIRE(placedTask);
    CHECK(static_cast<AiTaskMoveTo&>(*placedTask).MoveRequest().goalActor.IsNull());
    CHECK(static_cast<AiTaskMoveTo&>(*placedTask).MoveRequest().goalLocation.HasValue());
    placedTask.Reset();
    StopBrain(world, placedBrain);

    // 빈 key.
    scene.events.Clear();
    const MoveAgent empty = SpawnMoveAgent(world, start);
    const ObjectHandle emptyBrain =
        RunMoveTree(world, empty, fallback.Value(), fillTarget(ObjectHandle{}));
    REQUIRE(!emptyBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(logs.Count(LogLevel::Warning, EmptyActorTemplate) >= 1);
    CHECK(TaskEntries(world, emptyBrain) == 0);

    // controller 없음.
    scene.events.Clear();
    const ObjectHandle orphan = RunWithoutController(world, fallback.Value());
    REQUIRE(!orphan.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(logs.Count(LogLevel::Error, MissingControllerTemplate) >= 1);
}

// 8.12절: key 관찰 — 허용 오차 안 바뀜은 그대로, 밖이면 같은 task로 새 이동(Info). 더 높은
// Movement 주장이 task를 멈추면 노드는 기다리고 풀리면 끝까지 간다. 멈추면 task가 끝나고 표·
// 대기열이 빈다.
TEST(BtTaskMoveTo_ObserveAndAbort) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto observed = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, [&](BtTaskMoveTo& data) {
        data.blackboardKey.selectedKeyName = scene.N("Goal");
        data.observeBlackboardValue = true;
    });
    REQUIRE(observed);
    scene.control.For("Next").result = BtNodeResult::InProgress;

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-600.0, MoveLineY, 0.0);
    const Vec3d far(600.0, MoveLineY, 0.0);
    const Vec3d other(100.0, MoveLineY, 0.0);
    auto fillGoal = [far](BlackboardComponent& value) noexcept {
        return value.SetValueAsVector(BlackboardKey{0}, far);
    };

    const MoveAgent agent = SpawnMoveAgent(world, start);
    const ObjectHandle brain = RunMoveTree(world, agent, observed.Value(), fillGoal);
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    const GameplayTaskId firstId = task->Id();
    const AiRequestId firstMove = static_cast<AiTaskMoveTo&>(*task).MoveRequestId();

    REQUIRE(SetGoal(world, agent, far + Vec3d(0.0, MoveSmallShift, 0.0)));
    fixture.Frames(1);
    CHECK(logs.Count(LogLevel::Info, MovingAgainTemplate) == 0);
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequestId() == firstMove);

    REQUIRE(SetGoal(world, agent, other));
    fixture.Frames(1);
    CHECK(logs.Count(LogLevel::Info, MovingAgainTemplate) == 1);
    SharedPtr<GameplayTask> again = QueuedTask(world, agent);
    REQUIRE(again);
    CHECK(again->Id() == firstId);
    CHECK(static_cast<AiTaskMoveTo&>(*again).MoveRequestId() != firstMove);
    CHECK(TaskEntries(world, brain) == 1);
    again.Reset();
    task.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, agent), other) < MoveAgentRadius * 2.0);

    // 멈춤과 이어감.
    scene.events.Clear();
    const MoveAgent paused = SpawnMoveAgent(world, start);
    const ObjectHandle pausedBrain = RunMoveTree(world, paused, observed.Value(), fillGoal);
    REQUIRE(!pausedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> pausedTask = QueuedTask(world, paused);
    REQUIRE(pausedTask);
    ClaimMovement(world, paused, true);
    CHECK(pausedTask->IsPaused());
    fixture.Frames(MoveStartFrames);
    CHECK(NodeStatus(world, pausedBrain, "Move") == BtTaskStatus::Active);
    CHECK(TaskEntries(world, pausedBrain) == 1);
    CHECK(Ran(scene, "Next") == 0);
    ClaimMovement(world, paused, false);
    CHECK(pausedTask->IsActive());
    pausedTask.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, paused), far) < MoveAgentRadius * 2.0);

    // 멈추면 이동이 끝난다.
    const MoveAgent stopped = SpawnMoveAgent(world, start);
    const ObjectHandle stoppedBrain = RunMoveTree(world, stopped, observed.Value(), fillGoal);
    REQUIRE(!stoppedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> stoppedTask = QueuedTask(world, stopped);
    REQUIRE(stoppedTask);
    StopBrain(world, stoppedBrain);
    CHECK(stoppedTask->IsFinished());
    CHECK(TaskEntries(world, stoppedBrain) == 0);
    CHECK(QueueSize(world, stopped) == 0);
    fixture.Frames(1);
    CHECK(AgentStatus(world, stopped) == PathFollowingStatus::Idle);
}

// 8.10·8.12절: GameplayTaskBase — 기다리면 task 끝이 노드를 끝내고(결과는
// DetermineGameplayTaskResult), 멈춘 task는 표에 남고, 기다리지 않으면 즉시 결과다. 중단은 기다리면
// 취소, 아니면 owner 끝 표시(대기열 task는 노드 끝이 끝낸다). controller가 없으면 Error 뒤 실패.
TEST(BtTaskGameplayTaskBase_OwnerRouting) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto build = [&](uint64 id, bool selectorRoot, auto&& configure) noexcept {
        return BuildMoveTree<ai_fixture::TestGameplayTask>(scene, board, id, selectorRoot,
                                                           configure);
    };
    auto waiting = build(1, false, [](ai_fixture::TestGameplayTask&) noexcept {});
    auto failing = build(2, true, [](ai_fixture::TestGameplayTask& data) noexcept {
        data.finishResult = BtNodeResult::Failed;
    });
    auto instant = build(3, false, [](ai_fixture::TestGameplayTask& data) noexcept {
        data.waitForGameplayTask.defaultValue = false;
        data.finishOnActivate = true;
    });
    auto unwaited = build(4, false, [](ai_fixture::TestGameplayTask& data) noexcept {
        data.waitForGameplayTask.defaultValue = false;
    });
    REQUIRE(waiting);
    REQUIRE(failing);
    REQUIRE(instant);
    REQUIRE(unwaited);
    scene.control.For("Next").result = BtNodeResult::InProgress;

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d start(0.0, MoveLineY, 0.0);
    auto noFill = [](BlackboardComponent&) noexcept { return true; };

    // 기다림·멈춤·끝.
    const MoveAgent agent = SpawnMoveAgent(world, start);
    const ObjectHandle brain = RunMoveTree(world, agent, waiting.Value(), noFill);
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    CHECK(task->Owner() == brain);
    CHECK(task->IsActive());
    CHECK(TaskEntries(world, brain) == 1);
    CHECK(logs.Count(LogLevel::Info, ReadyTemplate) >= 1);
    ClaimMovement(world, agent, true);
    CHECK(task->IsPaused());
    fixture.Frames(MoveStartFrames);
    CHECK(TaskEntries(world, brain) == 1);
    CHECK(NodeStatus(world, brain, "Move") == BtTaskStatus::Active);
    ClaimMovement(world, agent, false);
    CHECK(task->IsActive());
    task->EndTask();
    CHECK(TaskEntries(world, brain) == 0);
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    task.Reset();

    // 결과 바꿈(selector가 다음 task로 간다).
    scene.events.Clear();
    const MoveAgent failAgent = SpawnMoveAgent(world, start);
    const ObjectHandle failBrain = RunMoveTree(world, failAgent, failing.Value(), noFill);
    REQUIRE(!failBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> failTask = QueuedTask(world, failAgent);
    REQUIRE(failTask);
    failTask->EndTask();
    failTask.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));

    // 기다리지 않고 바로 끝남.
    scene.events.Clear();
    const MoveAgent instantAgent = SpawnMoveAgent(world, start);
    const ObjectHandle instantBrain = RunMoveTree(world, instantAgent, instant.Value(), noFill);
    REQUIRE(!instantBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(TaskEntries(world, instantBrain) == 0);

    // 기다리면 중단이 task를 취소한다.
    const MoveAgent cancelAgent = SpawnMoveAgent(world, start);
    const ObjectHandle cancelBrain = RunMoveTree(world, cancelAgent, waiting.Value(), noFill);
    REQUIRE(!cancelBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> cancelled = QueuedTask(world, cancelAgent);
    REQUIRE(cancelled);
    StopBrain(world, cancelBrain);
    CHECK(cancelled->IsFinished());
    CHECK(!cancelled->HasOwnerFinished());
    CHECK(TaskEntries(world, cancelBrain) == 0);

    // 기다리지 않으면 중단은 owner 끝 표시만 하고, 대기열 task는 노드가 끝날 때 끝난다
    // (AutonomousAi task는 늘 Logic을 필요 자원으로 가져 대기열에 든다 — 7.7절).
    const MoveAgent endAgent = SpawnMoveAgent(world, start);
    const ObjectHandle endBrain = RunMoveTree(world, endAgent, unwaited.Value(), noFill);
    REQUIRE(!endBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> ended = QueuedTask(world, endAgent);
    REQUIRE(ended);
    StopBrain(world, endBrain);
    CHECK(ended->IsFinished());
    CHECK(ended->HasOwnerFinished());
    CHECK(QueueSize(world, endAgent) == 0);

    // controller 없음.
    const ObjectHandle orphan = RunWithoutController(world, waiting.Value());
    REQUIRE(!orphan.IsNull());
    fixture.Frames(MoveStartFrames);
    CHECK(logs.Count(LogLevel::Error, NoControllerTaskTemplate) >= 1);
    CHECK(TaskEntries(world, orphan) == 0);
}

// 8.11절: AI 설정 기본값·검사, ApplyAiSettings가 MoveTo 노드 기본값을 채움, 설정 문맥 없는 World.
TEST(AiSettings_MoveDefaults) {
    MoveNodeLogs logs;
    SystemAllocator allocator;
    AiSettings settings;
    CHECK(settings.acceptanceRadius == AiMoveDefaults::AcceptanceRadius);
    CHECK(settings.finishMoveOnGoalOverlap == AiMoveDefaults::FinishMoveOnGoalOverlap);
    CHECK(settings.acceptPartialPaths == AiMoveDefaults::AcceptPartialPaths);
    CHECK(settings.allowStrafing == AiMoveDefaults::AllowStrafing);
    CHECK(AiSettings::Validate(settings));

    AiSettings negative;
    negative.acceptanceRadius = -1.0;
    CHECK(AiSettings::Validate(negative).Error() == ErrorCode::InvalidArgument);
    AiSettings notNumber;
    notNumber.acceptanceRadius = platform::PlatformMath::QuietNaN<double>();
    CHECK(AiSettings::Validate(notNumber).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Warning, SettingsRejectedTemplate) == 2);

    BtTaskMoveTo node(allocator);
    CHECK(node.acceptableRadius.defaultValue ==
          static_cast<float>(AiMoveDefaults::AcceptanceRadius));
    CHECK(node.observedBlackboardValueTolerance.defaultValue ==
          static_cast<float>(AiMoveDefaults::AcceptanceRadius *
                             AiMoveDefaults::ObservedValueToleranceScale));
    CHECK(!node.allowStrafe.defaultValue);
    CHECK(node.allowPartialPath.defaultValue);
    CHECK(node.reachTestIncludesAgentRadius.defaultValue);
    CHECK(node.reachTestIncludesGoalRadius.defaultValue);
    CHECK(node.trackMovingGoal.defaultValue);
    CHECK(node.requireNavigableEndLocation.defaultValue);
    CHECK(node.projectGoalLocation.defaultValue);
    CHECK(!node.startFromPreviousPath.defaultValue);
    CHECK(!node.observeBlackboardValue);
    CHECK(!node.overrideFilter);

    AiSettings project;
    project.acceptanceRadius = SettingsRadius;
    project.finishMoveOnGoalOverlap = false;
    project.acceptPartialPaths = false;
    project.allowStrafing = true;
    node.ApplyAiSettings(project);
    CHECK(node.acceptableRadius.defaultValue == static_cast<float>(SettingsRadius));
    CHECK(node.observedBlackboardValueTolerance.defaultValue ==
          static_cast<float>(SettingsRadius * AiMoveDefaults::ObservedValueToleranceScale));
    CHECK(node.allowStrafe.defaultValue);
    CHECK(!node.allowPartialPath.defaultValue);
    CHECK(!node.reachTestIncludesAgentRadius.defaultValue);
    CHECK(!node.reachTestIncludesGoalRadius.defaultValue);

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    CHECK(AiSettings::Find(fixture.Current()) == nullptr);
}

} // namespace bt_move_node_tests_file

} // namespace rocks::test::ai_bt_run
