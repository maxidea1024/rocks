#pragma once

#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/AiControllerFunctions.h>
#include <Ai/AiSystem.h>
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

// AI4b 시험 공용 도우미다(Docs/Design/AiRuntime 8.15절): navmesh 바닥과 시험 Pawn이 있는
// Engine(MoveFixture), AiController 한 벌, 이동 트리 만들기, 로그 기록. 시험 파일은
// rocks::test::ai_bt_run::bt_move_test 안의 파일 namespace에서 이름 그대로 쓴다.
namespace rocks::test::ai_bt_run::bt_move_test {

inline constexpr float MoveAgentRadius = 34.0f;
inline constexpr float MoveAgentHalfHeight = 88.0f;
// 느린 이동(cm/s)이다 — 중간 상태를 보는 동안 목표에 닿지 않게.
inline constexpr double MoveSlowSpeed = 600.0;
inline constexpr int MoveFrameLimit = 600;
// 이동이 시작되기를 기다리는 frame이다.
inline constexpr int MoveStartFrames = 3;
inline constexpr double MoveFloorHalf = 1000.0;
inline constexpr double MoveSlabHalfZ = 10.0;
inline const Vec3d MoveVolumeScale(12.0, 12.0, 3.0);
// 시험 줄(y — tile 다각형 변을 피한다)과 navmesh 밖 높이다.
inline constexpr double MoveLineY = -137.3;
inline constexpr double MoveOffNavmeshHeight = 5000.0;
// 관찰 허용 오차 안쪽 이동(cm)이다(기본 허용 오차 4.75cm).
inline constexpr double MoveSmallShift = 2.0;
// 시험 AI 설정 값이다.
inline constexpr double SettingsRadius = 50.0;

inline constexpr const char* MissingControllerTemplate =
    "Behavior tree ({Asset}) task ({Node}) failed since AI controller is missing";
inline constexpr const char* EmptyActorTemplate =
    "Behavior tree ({Asset}) task ({Node}) tried to go to actor while blackboard key ({Key}) was "
    "empty";
inline constexpr const char* MovingAgainTemplate =
    "Behavior tree ({Asset}) task ({Node}) blackboard value for goal has changed; moving again";
inline constexpr const char* NoControllerTaskTemplate =
    "Behavior tree task ({Node}) can't create an AI task without an AI controller";
inline constexpr const char* ReadyTemplate =
    "{Node} is ready to execute gameplay task: {Task}, finish {How}";
inline constexpr const char* SettingsRejectedTemplate =
    "AI settings rejected: acceptanceRadius must be finite and not negative";

inline double MoveDistance2D(const Vec3d& a, const Vec3d& b) noexcept {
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
inline Result<void> RegisterMoveNodeTestType(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

inline Result<void> RegisterMoveNodeTestTypes(TypeRegistry& types) noexcept {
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
        subsystems[1] = AiSystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 2);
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
    WorldSubsystemType subsystems[2];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 바닥 상자와 경계 volume을 두고 짓는다.
inline bool BuildMoveFloor(World& world) noexcept {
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

// feet에 선 Pawn을 ControllerType(AiController 또는 그 파생)이 Possess한 한 벌이다(brain은
// RunBehaviorTree가 만든다).
template <class ControllerType = AiController>
MoveAgent SpawnMoveAgent(World& world, const Vec3d& feet) noexcept {
    MoveAgent agent;
    auto ai = world.SpawnActor<ControllerType>();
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

inline Vec3d AgentFeet(World& world, const MoveAgent& agent) noexcept {
    auto feet = world.With<NavMovementComponent>(
        agent.movement, [](NavMovementComponent& value) noexcept { return value.FeetLocation(); });
    return feet && feet.Value().HasValue() ? feet.Value().Value() : Vec3d();
}

inline PathFollowingStatus AgentStatus(World& world, const MoveAgent& agent) noexcept {
    auto status = world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept { return value.Status(); });
    return status ? status.Value() : PathFollowingStatus::Idle;
}

// agent의 gameplay task 대기열 첫 task다(없으면 null).
inline SharedPtr<GameplayTask> QueuedTask(World& world, const MoveAgent& agent) noexcept {
    auto task =
        world.With<GameplayTasksComponent>(agent.tasks, [](GameplayTasksComponent& value) noexcept {
            const Span<const SharedPtr<GameplayTask>> queue = value.PriorityQueue();
            return queue.Size() != 0 ? queue[0] : SharedPtr<GameplayTask>();
        });
    return task ? Move(task.Value()) : SharedPtr<GameplayTask>();
}

inline usize QueueSize(World& world, const MoveAgent& agent) noexcept {
    auto size =
        world.With<GameplayTasksComponent>(agent.tasks, [](GameplayTasksComponent& value) noexcept {
            return value.PriorityQueue().Size();
        });
    return size ? size.Value() : 0;
}

inline ObjectHandle BrainOf(World& world, const MoveAgent& agent) noexcept {
    auto brain = world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { return value.Brain(); });
    return brain ? brain.Value() : ObjectHandle{};
}

inline usize TaskEntries(World& world, ObjectHandle brain) noexcept {
    auto count =
        world.With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
            return value.GameplayTaskEntryCount();
        });
    return count ? count.Value() : NumericLimits<usize>::Max();
}

// 트리 blackboard로 controller blackboard를 쓰고 values를 넣은 뒤 트리를 돌린다(brain을
// 돌려준다).
template <class Fill>
inline ObjectHandle RunMoveTree(World& world, const MoveAgent& agent,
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

inline ObjectHandle SpawnMarker(World& world, const Vec3d& at) noexcept {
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
inline ObjectHandle MoveBoard(ai_bt_test::TreeEnv& scene) noexcept {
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

inline uint32 Ran(const ai_bt_test::TreeEnv& scene, StringView name) noexcept {
    return scene.events.CountOf(name, ai_fixture::TestEventKind::Execute);
}

// 실행 노드 name의 정적 설명이 expected인가.
inline bool DescriptionIs(const BehaviorTreeTemplateSet& set, StringView name,
                          StringView expected) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    return node != nullptr && node->StaticDescription(text).IsOk() && text.View() == expected;
}

// 돌리는 트리 task name의 상태다(없으면 Inactive).
inline BtTaskStatus NodeStatus(World& world, ObjectHandle brain, StringView name) noexcept {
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

inline void StopBrain(World& world, ObjectHandle brain) noexcept {
    CHECK(world.With<BehaviorTreeComponent>(
        brain, [](BehaviorTreeComponent& value) noexcept { value.StopTree(); }));
}

inline bool SetGoal(World& world, const MoveAgent& agent, const Vec3d& goal) noexcept {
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

inline void ClaimMovement(World& world, const MoveAgent& agent, bool claim) noexcept {
    CHECK(world.With<AiController>(agent.ai, [claim](AiController& value) noexcept {
        if (claim) {
            value.ClaimTaskResource(AiResourceMovement);
        } else {
            value.UnclaimTaskResource(AiResourceMovement);
        }
    }));
}

inline Name BehaviorName(World& world) noexcept {
    NamePool* names = world.Objects().Names();
    auto name = names != nullptr ? names->TryIntern("Behavior")
                                 : Result<Name>::Failure(ErrorCode::NotReady);
    return name ? name.Value() : Name{};
}

// controller 없이 actor에 brain·blackboard를 붙여 트리를 돌린다.
inline ObjectHandle
RunWithoutController(World& world, const SharedPtr<const BehaviorTreeTemplateSet>& set) noexcept {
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

} // namespace rocks::test::ai_bt_run::bt_move_test
