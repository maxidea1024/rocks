#include <Ai/AiOptionFlag.h>
#include <Ai/Tasks/AiTask.h>
#include <Ai/Tasks/AiTaskMoveTo.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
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

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// AI task와 이동 task 시험이다(Docs/Design/AiRuntime 7.7·7.8·7.10절): 위치 이동과 Logic 잠금, 이미
// 도착·요청 실패·우선순위, 더 높은 Movement task의 멈춤·다시 시작·다시 시작 실패 뒤 새 이동, 외부
// 요청(ForcedScript 끝·새 요청 무시·다른 id), 취소·owner 끝, 연속 추적. navmesh는 평평한 바닥이고
// 물리가 없어 Floating 이동은 받은 속도로 움직인다.
namespace rocks::test {

namespace ai_task_move_to_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr float AgentRadius = 34.0f;
constexpr float AgentHalfHeight = 88.0f;
// 느린 이동(cm/s)이다 — 멈춤을 보는 동안 목표에 닿지 않게.
constexpr double SlowSpeed = 600.0;
constexpr int MaxMoveFrames = 600;
constexpr int SettleFrames = 3;
// 바닥(윗면 z = 0)·경계 volume·시험 줄(y — tile 다각형 변을 피한다)이다.
constexpr double FloorHalf = 1000.0;
constexpr double SlabHalfZ = 10.0;
const Vec3d VolumeScale(12.0, 12.0, 3.0);
constexpr double NavLineY = -137.3;
constexpr double OffNavmeshHeight = 5000.0;
constexpr uint8 DefaultMinusOne = GameplayTaskPriority::Default - 1;

constexpr const char* IgnoreTemplate =
    "{Task}> ignoring OnRequestFinished, move was aborted by new request";
constexpr const char* ResumeFailedTemplate = "{Task}> Resume move failed, starting new one.";
constexpr const char* MismatchTemplate =
    "{Task}> received OnRequestFinished with not matching RequestID!";
constexpr const char* TrackingTemplate = "Continuous goal tracking requested, moving to: {Goal}";
constexpr const char* TrackingLockedTemplate =
    "AI move task continuous goal tracking can't change while the task is active";
constexpr const char* TrackingAgainTemplate =
    "{Task}> received OnRequestFinished and goal tracking is active! Moving again in next tick";

double Distance2D(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
}

// GameplayTasks 범주의 로그 template을 수준별로 센다.
class TaskLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 256;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != StringView("GameplayTasks") || count >= MaxRecords) {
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

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct TaskLogs {
    TaskLogs() noexcept : logs(allocator, MakeConfig()) {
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
    TaskLogCapture capture;
    LogSystem logs;
    LogInstallScope installed{logs};
};

class TaskTestMovement final : public FloatingPawnMovement {
    ROCKS_NATIVE_TYPE(TaskTestMovement, FloatingPawnMovement, 0x4c27e9a05b13d6f8ull,
                      0x93a0d6f1e48c2b57ull)

public:
    explicit TaskTestMovement(Allocator& allocator) noexcept : FloatingPawnMovement(allocator) {
    }
};

class TaskTestPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(TaskTestPawn, Pawn, 0xd58b1e3c07a94f62ull, 0x2f6c9a41b3e70d85ull)

public:
    explicit TaskTestPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<CapsuleComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        auto sized =
            GetWorld().With<CapsuleComponent>(root.Value(), [](CapsuleComponent& capsule) noexcept {
                return capsule.SetCapsuleSize(AgentRadius, AgentHalfHeight);
            });
        if (!sized) {
            return sized;
        }

        if (auto set = SetRootComponent(root.Value()); !set) {
            return set;
        }

        auto movement = GetWorld().AddComponent<TaskTestMovement>(Handle());
        if (!movement) {
            return Result<void>::Failure(movement.Error());
        }

        return GetWorld().With<TaskTestMovement>(
            movement.Value(),
            [](TaskTestMovement& value) noexcept { return value.SetMaxSpeed(SlowSpeed); });
    }
};

// 판단 컴포넌트다(BrainComponent는 Abstract — 잠금만 본다).
class TaskTestBrain final : public BrainComponent {
    ROCKS_NATIVE_TYPE(TaskTestBrain, BrainComponent, 0x7a1e5c93d02b4f86ull, 0xc68f2d0b14e97a35ull)

public:
    explicit TaskTestBrain(Allocator& allocator) noexcept : BrainComponent(allocator) {
    }
};

template <class T>
Result<void> RegisterTaskTestType(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTaskTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterTaskTestType<TaskTestMovement>(types);
    if (registered) {
        registered = RegisterTaskTestType<TaskTestPawn>(types);
    }

    if (registered) {
        registered = RegisterTaskTestType<TaskTestBrain>(types);
    }

    return registered;
}

struct Fixture {
    Fixture() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        subsystems[0] = NavigationWorldSubsystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterTaskTestTypes;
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

    ~Fixture() {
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

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 바닥 상자와 경계 volume을 두고 짓는다.
bool BuildFloor(World& world) noexcept {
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
        return value.SetBoxExtent(Vec3d(FloorHalf, FloorHalf, SlabHalfZ)).IsOk() &&
               value.SetRelativeLocation(Vec3d(0.0, 0.0, -SlabHalfZ)).IsOk();
    });
    auto rooted = world.With<Actor>(floor.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(box.Value()).IsOk();
    });
    auto volume = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)));
    return placed && placed.Value() && rooted && rooted.Value() && volume &&
           navigation->Rebuild().IsOk();
}

struct Agent {
    ObjectHandle ai;
    ObjectHandle pawn;
    ObjectHandle movement;
    ObjectHandle pathFollowing;
    ObjectHandle brain;
};

// feet에 선 Pawn을 brain 있는 AiController가 Possess한 한 벌이다.
Agent SpawnAgent(World& world, const Vec3d& feet) noexcept {
    Agent agent;
    auto ai = world.SpawnActor<AiController>();
    if (!ai) {
        return agent;
    }

    auto brain = world.AddComponent<TaskTestBrain>(ai.Value());
    if (!brain) {
        return agent;
    }

    auto set = world.With<AiController>(
        ai.Value(), [&](AiController& value) noexcept { return value.SetBrain(brain.Value()); });
    if (!set) {
        return agent;
    }

    const Vec3d at = feet + Vec3d(0.0, 0.0, static_cast<double>(AgentHalfHeight));
    auto pawn = world.SpawnActor<TaskTestPawn>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    if (!pawn) {
        return agent;
    }

    auto possessed = world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(pawn.Value()); });
    if (!possessed) {
        return agent;
    }

    auto movement = world.With<Pawn>(
        pawn.Value(), [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    auto pathFollowing = world.With<AiController>(
        ai.Value(), [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    agent.ai = ai.Value();
    agent.pawn = pawn.Value();
    agent.brain = brain.Value();
    agent.movement = movement ? movement.Value() : ObjectHandle{};
    agent.pathFollowing = pathFollowing ? pathFollowing.Value() : ObjectHandle{};
    return agent;
}

PathFollowingStatus StatusOf(World& world, const Agent& agent) noexcept {
    auto status = world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept { return value.Status(); });
    return status ? status.Value() : PathFollowingStatus::Idle;
}

Vec3d FeetOf(World& world, const Agent& agent) noexcept {
    auto feet = world.With<NavMovementComponent>(
        agent.movement, [](NavMovementComponent& value) noexcept { return value.FeetLocation(); });
    return feet && feet.Value().HasValue() ? feet.Value().Value() : Vec3d();
}

bool BrainLocked(World& world, const Agent& agent) noexcept {
    auto locked = world.With<BrainComponent>(
        agent.brain, [](BrainComponent& value) noexcept { return value.IsResourceLocked(); });
    return locked && locked.Value();
}

// 경로 추종 끝 알림 기록이다.
struct FinishRecord {
    int32 count = 0;
    PathFollowingResult last;
};

void RecordFinishes(World& world, const Agent& agent, FinishRecord& record) noexcept {
    FinishRecord* const target = &record;
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [target](PathFollowingComponent& value) noexcept {
            CHECK(value.requestFinished
                      .TryAddLambda(
                          [target](AiRequestId id, const PathFollowingResult& result) noexcept {
                              (void)id;
                              target->last = result;
                              ++target->count;
                          })
                      .IsOk());
        }));
}

// 이동 task 알림 기록이다.
struct TaskRecord {
    int32 finished = 0;
    int32 failed = 0;
    int32 taskFinished = 0;
    PathFollowingResultCode last = PathFollowingResultCode::Invalid;
    ObjectHandle controller;
};

void Watch(AiTaskMoveTo& task, TaskRecord& record) noexcept {
    TaskRecord* const target = &record;
    CHECK(
        task.moveFinished
            .TryAddLambda([target](PathFollowingResultCode code, ObjectHandle controller) noexcept {
                ++target->finished;
                target->last = code;
                target->controller = controller;
            })
            .IsOk());
    CHECK(task.requestFailed.TryAddLambda([target]() noexcept { ++target->failed; }).IsOk());
    CHECK(
        task.moveTaskFinished
            .TryAddLambda([target](PathFollowingResultCode code, ObjectHandle controller) noexcept {
                (void)code;
                (void)controller;
                ++target->taskFinished;
            })
            .IsOk());
}

SharedPtr<AiTaskMoveTo> MoveTask(World& world, const Agent& agent, const Vec3d& goal,
                                 ObjectHandle goalActor = {}, bool lockAiLogic = true,
                                 bool continuous = false) noexcept {
    auto made = AiTaskMoveTo::AiMoveTo(
        world, agent.ai, goal, goalActor, AiMoveRequest::DefaultAcceptanceRadius,
        AiOptionFlag::Default, AiOptionFlag::Default, true, lockAiLogic, continuous);
    return made ? Move(made.Value()) : SharedPtr<AiTaskMoveTo>();
}

bool RunUntilFinished(Fixture& fixture, const GameplayTask& task,
                      int limit = MaxMoveFrames) noexcept {
    for (int frame = 0; frame < limit && !task.IsFinished(); ++frame) {
        fixture.Frames(1);
    }

    return task.IsFinished();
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

bool MoveMarker(World& world, ObjectHandle marker, const Vec3d& at) noexcept {
    auto root =
        world.With<Actor>(marker, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return false;
    }

    auto moved = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(at).IsOk();
    });
    return moved && moved.Value();
}

} // namespace

// 7.8절: 위치 이동 — 우선순위 High, Movement 필요·주장과 Logic 주장(brain 잠금), 도착하면 Success
// 알림(moveFinished → moveTaskFinished)과 brain 풀림.
TEST(AiTaskMoveTo_MovesToLocation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloor(world));
    const Vec3d start(-300.0, NavLineY, 0.0);
    const Vec3d end(300.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());

    SharedPtr<AiTaskMoveTo> task = MoveTask(world, agent, end);
    REQUIRE(task);
    TaskRecord record;
    Watch(*task, record);
    CHECK(task->Priority() == AiTaskPriority::High);
    CHECK(task->IsPausable());
    CHECK(task->OwnerController() == agent.ai);
    CHECK(task->RequiredResources() == GameplayResourceSet::Of(AiResourceMovement));
    CHECK(task->ClaimedResources() ==
          GameplayResourceSet::Of(AiResourceMovement).AddId(AiResourceLogic));
    CHECK(task->MoveRequest().goalLocation.HasValue());
    CHECK(task->MoveRequest().reachTestIncludesAgentRadius);
    CHECK(task->MoveRequest().allowPartialPath);
    CHECK(task->MoveResult() == PathFollowingResultCode::Invalid);

    task->ReadyForActivation();
    CHECK(task->IsActive());
    CHECK(task->MoveRequestId().IsValid());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    CHECK(BrainLocked(world, agent));

    REQUIRE(RunUntilFinished(fixture, *task));
    CHECK(task->MoveResult() == PathFollowingResultCode::Success);
    CHECK(record.finished == 1);
    CHECK(record.last == PathFollowingResultCode::Success);
    CHECK(record.controller == agent.ai);
    CHECK(record.taskFinished == 1);
    CHECK(record.failed == 0);
    CHECK(!BrainLocked(world, agent));
    CHECK(Distance2D(FeetOf(world, agent), end) < AgentRadius * 2.0);
}

// 7.7·7.8절: 이미 도착은 바로 Success, 투영 실패는 requestFailed(Invalid), controller가 아니면
// InvalidArgument, AutonomousAi는 Logic을 필요 자원으로만, 우선순위 없으면 owner 기본(126).
TEST(AiTaskMoveTo_AtGoalFailureAndPriorities) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloor(world));
    const Vec3d start(-300.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());

    SharedPtr<AiTaskMoveTo> atGoal = MoveTask(world, agent, start);
    REQUIRE(atGoal);
    TaskRecord atGoalRecord;
    Watch(*atGoal, atGoalRecord);
    atGoal->ReadyForActivation();
    CHECK(atGoal->IsFinished());
    CHECK(atGoal->MoveResult() == PathFollowingResultCode::Success);
    CHECK(atGoalRecord.finished == 1);
    CHECK(atGoalRecord.taskFinished == 1);
    CHECK(!BrainLocked(world, agent));

    auto unprojected =
        AiTaskMoveTo::AiMoveTo(world, agent.ai, Vec3d(0.0, NavLineY, OffNavmeshHeight), {},
                               AiMoveRequest::DefaultAcceptanceRadius, AiOptionFlag::Default,
                               AiOptionFlag::Default, true, true, false, AiOptionFlag::Enable);
    REQUIRE(unprojected);
    TaskRecord failedRecord;
    Watch(*unprojected.Value(), failedRecord);
    unprojected.Value()->ReadyForActivation();
    CHECK(unprojected.Value()->IsFinished());
    CHECK(unprojected.Value()->MoveResult() == PathFollowingResultCode::Invalid);
    CHECK(failedRecord.failed == 1);
    CHECK(failedRecord.finished == 0);
    CHECK(failedRecord.taskFinished == 1);

    CHECK(AiTaskMoveTo::AiMoveTo(world, agent.pawn, start, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(AiTask::AiControllerForActor(world, agent.pawn) == agent.ai);
    CHECK(AiTask::AiControllerForActor(world, agent.ai) == agent.ai);
    CHECK(AiTask::AiControllerForActor(world, agent.movement).IsNull());

    auto autonomous =
        AiTask::NewAiTask<AiTaskMoveTo>(world, agent.ai, {}, AiTaskPriority::AutonomousAi, Name());
    REQUIRE(autonomous);
    CHECK(autonomous.Value()->RequiredResources() ==
          GameplayResourceSet::Of(AiResourceMovement).AddId(AiResourceLogic));
    CHECK(autonomous.Value()->ClaimedResources() == GameplayResourceSet::Of(AiResourceMovement));
    auto ownerDefault = AiTask::NewAiTask<AiTaskMoveTo>(world, agent.ai, {}, {}, Name());
    REQUIRE(ownerDefault);
    CHECK(ownerDefault.Value()->Priority() == DefaultMinusOne);
    CHECK(ownerDefault.Value()->RequiredResources() == GameplayResourceSet::Of(AiResourceMovement));
}

// 7.8절: 더 높은 Movement task가 이동을 멈추고 끝나면 잇는다. 멈춘 동안 다른 새 요청(ForcedScript
// 아님)은 무시하고, 다시 시작이 실패하면 새 이동으로 끝까지 간다.
TEST(AiTaskMoveTo_PausedByHigherMovementTask) {
    TaskLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloor(world));
    const Vec3d start(-600.0, NavLineY, 0.0);
    const Vec3d end(600.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    SharedPtr<AiTaskMoveTo> task = MoveTask(world, agent, end);
    REQUIRE(task);
    TaskRecord record;
    Watch(*task, record);
    task->ReadyForActivation();
    fixture.Frames(SettleFrames);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);

    auto first = GameplayTaskClaimResource::ClaimResource(world, agent.ai, AiResourceMovement,
                                                          AiTaskPriority::Ultimate, Name());
    REQUIRE(first);
    first.Value()->ReadyForActivation();
    CHECK(first.Value()->IsActive());
    CHECK(task->IsPaused());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Paused);
    const Vec3d paused = FeetOf(world, agent);
    fixture.Frames(SettleFrames);
    CHECK(Distance2D(FeetOf(world, agent), paused) < 1.0);
    first.Value()->EndTask();
    CHECK(task->IsActive());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    CHECK(logs.Count(LogLevel::Info, ResumeFailedTemplate) == 0);

    auto second = GameplayTaskClaimResource::ClaimResource(world, agent.ai, AiResourceMovement,
                                                           AiTaskPriority::Ultimate, Name());
    REQUIRE(second);
    second.Value()->ReadyForActivation();
    CHECK(task->IsPaused());
    const AiRequestId pausedId = task->MoveRequestId();
    // 뒤쪽(지금 자리에서 agent 반경보다 멀다 — 이미 도착이 아니다)으로 가는 다른 새 요청이다.
    const Vec3d behind(-900.0, NavLineY, 0.0);
    auto other = world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        return value.MoveTo(AiMoveRequest::ToLocation(behind));
    });
    REQUIRE(other);
    CHECK(other.Value().code == PathFollowingRequestResultCode::RequestSuccessful);
    CHECK(logs.Count(LogLevel::Info, IgnoreTemplate) == 1);
    CHECK(task->MoveRequestId() == pausedId);
    second.Value()->EndTask();
    CHECK(task->IsActive());
    CHECK(logs.Count(LogLevel::Info, ResumeFailedTemplate) == 1);
    CHECK(!(task->MoveRequestId() == pausedId));

    REQUIRE(RunUntilFinished(fixture, *task));
    CHECK(task->MoveResult() == PathFollowingResultCode::Success);
    CHECK(record.finished == 1);
    CHECK(Distance2D(FeetOf(world, agent), end) < AgentRadius * 2.0);
}

// 7.8절: 외부 MoveToLocation(ForcedScript)은 task를 Aborted로 끝낸다. 즉시 끝내기의 새 id는 다른
// id Warning이고 앞 요청의 NewRequest 끝은 무시한다. 취소는 이동을 OwnerFinished로 끝내고(알림
// 없음), UnPossess는 task를 owner 끝으로 끝낸다.
TEST(AiTaskMoveTo_ExternalRequestsCancelAndOwnerEnd) {
    TaskLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloor(world));
    const Vec3d start(-600.0, NavLineY, 0.0);
    const Vec3d end(600.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    FinishRecord finishes;
    RecordFinishes(world, agent, finishes);

    SharedPtr<AiTaskMoveTo> forced = MoveTask(world, agent, end);
    REQUIRE(forced);
    TaskRecord forcedRecord;
    Watch(*forced, forcedRecord);
    forced->ReadyForActivation();
    fixture.Frames(SettleFrames);
    auto external = world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { return value.MoveToLocation(start); });
    REQUIRE(external);
    CHECK(forced->IsFinished());
    CHECK(forced->MoveResult() == PathFollowingResultCode::Aborted);
    CHECK(forcedRecord.finished == 1);
    CHECK(forcedRecord.last == PathFollowingResultCode::Aborted);

    SharedPtr<AiTaskMoveTo> stale = MoveTask(world, agent, end);
    REQUIRE(stale);
    stale->ReadyForActivation();
    CHECK(stale->IsActive());
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            (void)value.RequestMoveWithImmediateFinish(PathFollowingResultCode::Invalid);
        }));
    CHECK(logs.Count(LogLevel::Info, IgnoreTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, MismatchTemplate) == 1);
    CHECK(stale->IsActive());
    stale->ExternalCancel();
    CHECK(stale->IsFinished());

    SharedPtr<AiTaskMoveTo> cancelled = MoveTask(world, agent, end);
    REQUIRE(cancelled);
    TaskRecord cancelledRecord;
    Watch(*cancelled, cancelledRecord);
    cancelled->ReadyForActivation();
    fixture.Frames(SettleFrames);
    const int32 before = finishes.count;
    cancelled->ExternalCancel();
    CHECK(cancelled->IsFinished());
    REQUIRE(finishes.count == before + 1);
    CHECK(finishes.last.HasFlag(PathFollowingResultFlags::OwnerFinished));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
    CHECK(cancelledRecord.taskFinished == 0);
    CHECK(!BrainLocked(world, agent));

    SharedPtr<AiTaskMoveTo> owned = MoveTask(world, agent, end);
    REQUIRE(owned);
    owned->ReadyForActivation();
    fixture.Frames(SettleFrames);
    CHECK(world.With<Controller>(agent.ai, [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(owned->IsFinished());
    CHECK(owned->HasOwnerFinished());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
}

// 7.8절: 연속 추적 — Actor 목표는 도착 뒤 다음 Tick에 다시 이동하고 목표가 움직이면 따라간다.
// 위치 목표는 도착하면 끝난다.
TEST(AiTaskMoveTo_ContinuousGoalTracking) {
    TaskLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloor(world));
    const Vec3d start(-300.0, NavLineY, 0.0);
    const Vec3d near(0.0, NavLineY, 0.0);
    const Vec3d far(400.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    const ObjectHandle marker = SpawnMarker(world, near);
    REQUIRE(!marker.IsNull());

    SharedPtr<AiTaskMoveTo> tracking = MoveTask(world, agent, Vec3d(), marker, false, true);
    REQUIRE(tracking);
    CHECK(tracking->UsesContinuousGoalTracking());
    CHECK(tracking->IsTickingTask());
    tracking->ReadyForActivation();
    CHECK(logs.Count(LogLevel::Info, TrackingTemplate) == 1);
    for (int frame = 0;
         frame < MaxMoveFrames && logs.Count(LogLevel::Info, TrackingAgainTemplate) == 0; ++frame) {
        fixture.Frames(1);
    }

    CHECK(logs.Count(LogLevel::Info, TrackingAgainTemplate) >= 1);
    CHECK(tracking->IsActive());
    CHECK(Distance2D(FeetOf(world, agent), near) < AgentRadius * 3.0);

    // 활성 중에는 연속 추적을 바꾸지 않는다(7.12절 — Tick 목록은 활성화 때 정한다).
    tracking->SetContinuousGoalTracking(false);
    CHECK(logs.Count(LogLevel::Error, TrackingLockedTemplate) == 1);
    CHECK(tracking->UsesContinuousGoalTracking());
    CHECK(tracking->IsTickingTask());

    REQUIRE(MoveMarker(world, marker, far));
    fixture.Frames(SettleFrames);
    CHECK(tracking->IsActive());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    for (int frame = 0;
         frame < MaxMoveFrames && Distance2D(FeetOf(world, agent), far) >= AgentRadius * 3.0;
         ++frame) {
        fixture.Frames(1);
    }

    CHECK(Distance2D(FeetOf(world, agent), far) < AgentRadius * 3.0);
    CHECK(tracking->IsActive());
    tracking->ExternalCancel();
    CHECK(tracking->IsFinished());

    SharedPtr<AiTaskMoveTo> location = MoveTask(world, agent, start, {}, false, true);
    REQUIRE(location);
    location->ReadyForActivation();
    REQUIRE(RunUntilFinished(fixture, *location));
    CHECK(location->MoveResult() == PathFollowingResultCode::Success);
}

} // namespace ai_task_move_to_tests_file

} // namespace rocks::test
