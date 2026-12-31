#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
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
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaTable.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// AI 이동 요청 시험이다(Docs/Design/EngineRuntime 39.5·39.7절, CR39d). 물리가 없는 World라 Floating
// 이동은 받은 속도로 움직인다. navmesh는 평평한 바닥(Static — Rebuild가 빌드 번호를 바꿔 관찰한
// 경로를 모두 죽인다)이다.
using namespace rocks;
namespace gameplay_ai_move_request_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr float AgentRadius = 34.0f;
constexpr float AgentHalfHeight = 88.0f;
// 느린 이동(cm/s)이다 — 관찰 간격(0.5초) 몇 번 동안 목표에 닿지 않게.
constexpr double SlowSpeed = 600.0;
constexpr int MaxMoveFrames = 600;
// 바닥(윗면 z = 0)·경계 volume·시험 줄(y — tile 다각형 변을 피한다)이다.
constexpr double FloorHalf = 1000.0;
constexpr double SlabHalfZ = 10.0;
const Vec3d VolumeScale(12.0, 12.0, 3.0);
constexpr double NavLineY = -137.3;
constexpr double OffNavmeshHeight = 5000.0;
// 바닥을 volume 밖으로 내리는 높이다(다시 지으면 navmesh가 빈다).
constexpr double SunkFloorZ = -5000.0;
// 목표 이동 관찰: 다시 찾지 않는 거리·다시 찾는 거리(cm)와 한 번은 보게 되는 프레임 수다.
constexpr double UnderTether = 99.0;
constexpr double OverTether = 102.0;
constexpr int ObservationFrames = 40;
// 끝점 비교 허용(cm — navmesh 투영 높이 차를 넘는다).
constexpr double EndTolerance = 1.0;
// 다시 찾기 실패가 끝 알림이 될 때까지 기다리는 프레임 상한이다.
constexpr int RepathFailFrames = 5;

double Distance2D(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
}

class MoveTestMovement final : public FloatingPawnMovement {
    ROCKS_NATIVE_TYPE(MoveTestMovement, FloatingPawnMovement, 0x6d0b3f2a91c47e58ull,
                      0xa41f7c0e2d95b863ull)

public:
    explicit MoveTestMovement(Allocator& allocator) noexcept : FloatingPawnMovement(allocator) {
    }
};

class MoveTestPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(MoveTestPawn, Pawn, 0x2e97c4a1b03f5d76ull, 0x58c1e3a7d40b9f22ull)

public:
    explicit MoveTestPawn(Allocator& allocator) noexcept : Pawn(allocator) {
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

        auto movement = GetWorld().AddComponent<MoveTestMovement>(Handle());
        if (!movement) {
            return Result<void>::Failure(movement.Error());
        }

        auto slowed = GetWorld().With<MoveTestMovement>(
            movement.Value(),
            [](MoveTestMovement& value) noexcept { return value.SetMaxSpeed(SlowSpeed); });
        return slowed;
    }
};

// 끝 알림 차례 기록이다: 'E'는 moveCompleted, 'H'는 OnMoveCompleted hook.
struct CompletionLog {
    char order[8] = {};
    usize count = 0;
    PathFollowingResultCode codes[4] = {};
    usize codeCount = 0;
    // 0이 아니면 첫 hook이 이 위치로 새 MoveToLocation을 부른다.
    bool chain = false;
    Vec3d chainTarget;
    PathFollowingRequestResult chained;

    void Push(char mark) noexcept {
        if (count + 1 < sizeof(order)) {
            order[count++] = mark;
        }
    }
};

// hook 차례를 기록하고 끝 알림 안에서 새 이동을 부를 수 있는 AiController다.
class OrderAiController final : public AiController {
    ROCKS_NATIVE_TYPE(OrderAiController, AiController, 0x91f3a6d02c7b48e5ull, 0x3d7e05b9c1a2f864ull)

public:
    explicit OrderAiController(Allocator& allocator) noexcept : AiController(allocator) {
    }

    CompletionLog* log = nullptr;

protected:
    void OnMoveCompleted(AiRequestId requestId,
                         const PathFollowingResult& result) noexcept override {
        (void)requestId;
        if (log == nullptr) {
            return;
        }

        log->Push('H');
        if (log->codeCount < 4) {
            log->codes[log->codeCount++] = result.code;
        }

        if (log->chain) {
            log->chain = false;
            log->chained = MoveToLocation(log->chainTarget);
        }
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<MoveTestMovement>(types);
    if (registered) {
        registered = RegisterOne<MoveTestPawn>(types);
    }

    if (registered) {
        registered = RegisterOne<OrderAiController>(types);
    }

    return registered;
}

struct Fixture {
    explicit Fixture(bool withNavigation = true) noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        if (withNavigation) {
            subsystems[0] = NavigationWorldSubsystem::Type();
            game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        }

        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterTestTypes;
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

// 바닥 상자와 경계 volume을 두고 짓는다. 바닥 상자 component handle이다.
ObjectHandle BuildFloor(World& world, NavigationWorldSubsystem& navigation) noexcept {
    auto floor = world.SpawnActor<Actor>();
    if (!floor) {
        return {};
    }

    auto box = world.AddComponent<BoxComponent>(floor.Value());
    if (!box) {
        return {};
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
    if (!placed || !placed.Value() || !rooted || !rooted.Value() || !volume ||
        !navigation.Rebuild()) {
        return {};
    }

#if ROCKS_WITH_EDITOR_DATA
    // 기본은 늘 읽는 Actor이고 바꿀 수 있다(Docs/Design/WorldStreaming 2.3절 표).
    auto streaming =
        world.With<NavMeshBoundsVolume>(volume.Value(), [](NavMeshBoundsVolume& value) noexcept {
            return !value.IsSpatiallyLoaded() && value.CanBeSpatiallyLoaded();
        });
    CHECK(streaming && streaming.Value());
#endif

    return box.Value();
}

struct Agent {
    ObjectHandle ai;
    ObjectHandle pawn;
    ObjectHandle movement;
    ObjectHandle pathFollowing;
};

// feet에 선 Pawn을 AI(기본 AiController 또는 OrderAiController)가 Possess한 한 벌이다.
template <class Controller>
Agent SpawnAgent(World& world, const Vec3d& feet) noexcept {
    Agent agent;
    auto ai = world.SpawnActor<Controller>();
    if (!ai) {
        return agent;
    }

    agent.ai = ai.Value();
    const Vec3d at = feet + Vec3d(0.0, 0.0, static_cast<double>(AgentHalfHeight));
    auto pawn = world.SpawnActor<MoveTestPawn>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    if (!pawn) {
        return agent;
    }

    agent.pawn = pawn.Value();
    auto possessed = world.With<rocks::Controller>(
        agent.ai, [&](rocks::Controller& value) noexcept { return value.Possess(agent.pawn); });
    if (!possessed) {
        return agent;
    }

    auto movement = world.With<Pawn>(
        agent.pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    auto pathFollowing = world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    agent.movement = movement ? movement.Value() : ObjectHandle{};
    agent.pathFollowing = pathFollowing ? pathFollowing.Value() : ObjectHandle{};
    return agent;
}

struct FinishRecord {
    int32 count = 0;
    AiRequestId lastId;
    PathFollowingResult last;
};

void Record(World& world, const Agent& agent, FinishRecord& record) noexcept {
    FinishRecord* const target = &record;
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [target](PathFollowingComponent& value) noexcept {
            CHECK(value.requestFinished
                      .TryAddLambda(
                          [target](AiRequestId id, const PathFollowingResult& result) noexcept {
                              target->lastId = id;
                              target->last = result;
                              ++target->count;
                          })
                      .IsOk());
        }));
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

NavPathWatchId WatchOf(World& world, const Agent& agent) noexcept {
    auto id = world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { return value.PathWatchId(); });
    return id ? id.Value() : InvalidNavPathWatchId;
}

// 지금 경로의 점 수와 마지막 점이다(경로가 없으면 0).
struct PathShape {
    usize count = 0;
    Vec3d last;
    uint64 buildSerial = 0;
};

PathShape ShapeOf(World& world, const Agent& agent) noexcept {
    auto shape = world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            PathShape result;
            const NavPath* path = value.Path();
            if (path != nullptr && !path->points.IsEmpty()) {
                result.count = path->points.Size();
                result.last = path->points.Last().location;
                result.buildSerial = path->navMeshBuildSerial;
            }

            return result;
        });
    return shape ? shape.Value() : PathShape{};
}

PathFollowingRequestResult MoveToLocation(World& world, const Agent& agent, const Vec3d& dest,
                                          bool usePathfinding = true,
                                          bool projectDestination = false) noexcept {
    auto moved = world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        return value.MoveToLocation(dest, AiMoveRequest::DefaultAcceptanceRadius, true,
                                    usePathfinding, projectDestination);
    });
    return moved ? moved.Value() : PathFollowingRequestResult{};
}

int RunUntilIdle(Fixture& fixture, World& world, const Agent& agent,
                 int limit = MaxMoveFrames) noexcept {
    for (int frame = 1; frame <= limit; ++frame) {
        fixture.Frames(1);
        if (StatusOf(world, agent) == PathFollowingStatus::Idle) {
            return frame;
        }
    }

    return limit;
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

// 영구 Level의 WorldSettings로 navigation을 끈다.
Result<void> TurnMapNavigationOff(World& world, PreparedLevel*, void*) noexcept {
    return world.WithWorldSettings<WorldSettings>(
        [](WorldSettings& value) noexcept { value.navigation.enabled = false; });
}

// Navigation 시험 접점을 거는 범위다.
struct HooksScope {
    explicit HooksScope(const navigation::NavTileJobTestHooks& value) noexcept : hooks(value) {
        navigation::SetTileJobHooksForTesting(&hooks);
    }

    ~HooksScope() {
        navigation::SetTileJobHooksForTesting(nullptr);
    }

    navigation::NavTileJobTestHooks hooks;
};

} // namespace

// 39.5절: MoveToLocation — 투영 실패는 Failed와 Invalid 즉시 끝, 이미 도착은 AlreadyAtGoal과
// Success 즉시 끝, 직선 이동(관찰 없음), navmesh 경로(관찰)·outPath 사본, 무효 요청은 id 없는
// Failed다.
TEST(AiMove_MoveToLocationResults) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(!BuildFloor(world, *navigation).IsNull());
    const Vec3d start(-300.0, NavLineY, 0.0);
    const Vec3d end(300.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent<AiController>(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);

    const PathFollowingRequestResult unprojected =
        MoveToLocation(world, agent, Vec3d(0.0, NavLineY, OffNavmeshHeight), true, true);
    CHECK(unprojected.code == PathFollowingRequestResultCode::Failed);
    CHECK(unprojected.moveId.IsValid());
    REQUIRE(record.count == 1);
    CHECK(record.lastId == unprojected.moveId);
    CHECK(record.last.code == PathFollowingResultCode::Invalid);

    const PathFollowingRequestResult atGoal = MoveToLocation(world, agent, start);
    CHECK(atGoal.code == PathFollowingRequestResultCode::AlreadyAtGoal);
    REQUIRE(record.count == 2);
    CHECK(record.lastId == atGoal.moveId);
    CHECK(record.last.code == PathFollowingResultCode::Success);

    const PathFollowingRequestResult straight = MoveToLocation(world, agent, end, false);
    CHECK(straight.code == PathFollowingRequestResultCode::RequestSuccessful);
    CHECK(world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { CHECK(value.AllowsStrafe()); }));
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(value.HasDirectPath());
            CHECK(value.PathWatchId() == InvalidNavPathWatchId);
        }));
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 3);
    CHECK(record.lastId == straight.moveId);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, agent), end) < AgentRadius * 2.0);

    // navmesh 경로: 관찰하고 outPath에 사본을 둔다.
    NavPath copy(fixture.allocator);
    auto viaMoveTo = world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        return value.MoveTo(AiMoveRequest::ToLocation(start), &copy);
    });
    REQUIRE(viaMoveTo);
    CHECK(viaMoveTo.Value().code == PathFollowingRequestResultCode::RequestSuccessful);
    CHECK(copy.points.Size() >= 2u);
    CHECK(!copy.corridor.IsEmpty());
    CHECK(Distance2D(copy.points.Last().location, start) < EndTolerance);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(!value.HasDirectPath());
            CHECK(value.PathWatchId() != InvalidNavPathWatchId);
            CHECK(!value.IsObservingGoal());
        }));
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 4);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(WatchOf(world, agent) == InvalidNavPathWatchId);
    CHECK(navigation->WatchedPathCount() == 0u);

    // 목표가 없는 요청·사라진 목표 Actor는 id 없이 Failed다(즉시 끝내지 않는다).
    auto invalid = world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { return value.MoveTo(AiMoveRequest{}); });
    REQUIRE(invalid);
    CHECK(invalid.Value().code == PathFollowingRequestResultCode::Failed);
    CHECK(!invalid.Value().moveId.IsValid());
    const ObjectHandle gone = SpawnMarker(world, end);
    REQUIRE(!gone.IsNull());
    REQUIRE(world.DestroyActor(gone));
    auto goneMove = world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { return value.MoveToActor(gone); });
    REQUIRE(goneMove);
    CHECK(goneMove.Value().code == PathFollowingRequestResultCode::Failed);
    CHECK(!goneMove.Value().moveId.IsValid());
    CHECK(record.count == 4);
}

// 39.5절: World NavigationSystem이 없으면 직선 이동도 질의를 만들지 못해 Failed와 Invalid 즉시
// 끝이다.
TEST(AiMove_NoNavigationFails) {
    FinishRecord record;
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent<AiController>(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const PathFollowingRequestResult moved =
        MoveToLocation(world, agent, Vec3d(500.0, 0.0, 0.0), false);
    CHECK(moved.code == PathFollowingRequestResultCode::Failed);
    CHECK(moved.moveId.IsValid());
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Invalid);
    NavPathQuery query;
    auto built = world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        return value.BuildPathfindingQuery(AiMoveRequest::ToLocation(Vec3d(1.0, 0.0, 0.0)), Vec3d(),
                                           query);
    });
    REQUIRE(built);
    CHECK(!built.Value());
}

// 맵이 navigation을 끈 World는 NavigationSystem이 있어도 없는 것과 같다(Docs/Design/Navigation
// 12.4절): 투영하지 않고 직선 이동도 질의를 만들지 못한다.
TEST(AiMove_MapWithoutNavigationFails) {
    FinishRecord record;
    Fixture fixture;
    fixture.game.defaultMap.populate = &TurnMapNavigationOff;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(world.GetNavigationSystem() != nullptr);
    CHECK(!world.GetNavigationSystem()->HasNavigation());
    const Agent agent = SpawnAgent<AiController>(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    int finished = 0;
    for (const bool usePathfinding : {false, true}) {
        const PathFollowingRequestResult moved =
            MoveToLocation(world, agent, Vec3d(500.0, 0.0, 0.0), usePathfinding, true);
        CHECK(moved.code == PathFollowingRequestResultCode::Failed);
        CHECK(moved.moveId.IsValid());
        ++finished;
        REQUIRE(record.count == finished);
        CHECK(record.last.code == PathFollowingResultCode::Invalid);
    }
}

// 39.5절: 질의 만들기 — filter·표지, 비용 상한 heuristic(무한 배수·clamp 최소), 기본 filter 사본.
TEST(AiMove_BuildQueryAndCostLimit) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(!BuildFloor(world, *navigation).IsNull());
    const Agent agent = SpawnAgent<AiController>(world, Vec3d(-500.0, NavLineY, 0.0));
    REQUIRE(!agent.pathFollowing.IsNull());
    auto scale = navigation->HeuristicScale();
    REQUIRE(scale);
    CHECK(scale.Value() == static_cast<double>(DefaultNavHeuristicScale));

    NavQueryFilter filter(fixture.allocator);
    filter.excludeFlags = 4;
    const Vec3d from(-500.0, NavLineY, 0.0);
    const Vec3d to(500.0, NavLineY, 0.0);
    const auto build = [&](const AiMoveRequest& request) noexcept {
        NavPathQuery query;
        auto built = world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
            return value.BuildPathfindingQuery(request, from, query);
        });
        CHECK(built && built.Value());
        return query;
    };

    AiMoveRequest request = AiMoveRequest::ToLocation(to);
    request.filter = &filter;
    request.allowPartialPath = false;
    request.requireNavigableEndLocation = false;
    NavPathQuery query = build(request);
    CHECK(query.start.Equals(from, 0.0));
    CHECK(query.end.Equals(to, 0.0));
    CHECK(query.filter == &filter);
    CHECK(!query.allowPartialPaths);
    CHECK(!query.requireNavigableEndLocation);
    CHECK(query.costLimit == UnlimitedNavPathCost);

    request.applyCostLimitFromHeuristic = true;
    CHECK(build(request).costLimit == UnlimitedNavPathCost);
    request.costLimitFactor = 2.0;
    const double distance = Distance(from, to);
    CHECK(math::Abs(build(request).costLimit - 2.0 * scale.Value() * distance) < 1.0e-9);
    request.costLimitFactor = 0.1;
    request.minimumCostLimit = 500.0;
    CHECK(build(request).costLimit == 500.0);
    // 배율은 요청 filter의 것이다(UE NavFilter->GetHeuristicScale — 생성 배율 × filter의 가장 낮은
    // 이동 비용). 기본 area 표의 가장 낮은 비용은 1이다.
    auto filtered = navigation->HeuristicScale({}, &filter);
    REQUIRE(filtered);
    CHECK(filtered.Value() == scale.Value());
    // 잘못된 filter(비유한 덮어쓰기)는 InvalidArgument다.
    NamePool* const names = world.Objects().Names();
    REQUIRE(names != nullptr);
    auto defaultArea = names->TryIntern(NavAreaDefaultName);
    REQUIRE(defaultArea);
    NavQueryFilter broken(fixture.allocator);
    NavFilterArea nan;
    nan.area = defaultArea.Value();
    nan.overrideTravelCost = true;
    nan.travelCostOverride = platform::PlatformMath::QuietNaN<float>();
    CHECK(broken.areas.TryPushBack(nan));
    CHECK(navigation->HeuristicScale({}, &broken).Error() == ErrorCode::InvalidArgument);

    // 기본 filter는 사본이고 null이 지운다.
    CHECK(world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        CHECK(value.DefaultNavigationFilter() == nullptr);
        CHECK(value.SetDefaultNavigationFilter(&filter));
        const NavQueryFilter* stored = value.DefaultNavigationFilter();
        REQUIRE(stored != nullptr);
        CHECK(stored != &filter);
        CHECK(stored->excludeFlags == 4u);
        CHECK(value.SetDefaultNavigationFilter(nullptr));
        CHECK(value.DefaultNavigationFilter() == nullptr);
    }));
}

// 39.5절: 이전 경로 합치기 — 점·통로(이어지는 다각형 하나 뺌), 끝·첫 점이 다르면 그대로, MoveTo의
// startFromPreviousPath.
TEST(AiMove_MergePaths) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(!BuildFloor(world, *navigation).IsNull());
    const Vec3d start(-600.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent<AiController>(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());

    const auto point = [](double x, NavPolyRef ref) noexcept {
        NavPathPoint value;
        value.location = Vec3d(x, 0.0, 0.0);
        value.polyRef = ref;
        return value;
    };
    NavPath current(fixture.allocator);
    for (const NavPathPoint& value : {point(0.0, 1), point(100.0, 2), point(200.0, 3)}) {
        REQUIRE(current.points.TryPushBack(value));
    }

    for (const NavPolyRef ref : {NavPolyRef{1}, NavPolyRef{2}, NavPolyRef{3}}) {
        REQUIRE(current.corridor.TryPushBack(ref));
    }

    NavPath next(fixture.allocator);
    REQUIRE(next.points.TryPushBack(point(200.0, 3)));
    REQUIRE(next.points.TryPushBack(point(300.0, 4)));
    REQUIRE(next.corridor.TryPushBack(NavPolyRef{3}));
    REQUIRE(next.corridor.TryPushBack(NavPolyRef{4}));
    CHECK(world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { value.MergePaths(current, 1, next); }));
    REQUIRE(next.points.Size() == 3u);
    CHECK(next.points[0].location.x == 100.0);
    CHECK(next.points[1].location.x == 200.0);
    CHECK(next.points[2].location.x == 300.0);
    REQUIRE(next.corridor.Size() == 3u);
    CHECK(next.corridor[0] == NavPolyRef{2});
    CHECK(next.corridor[1] == NavPolyRef{3});
    CHECK(next.corridor[2] == NavPolyRef{4});

    NavPath apart(fixture.allocator);
    REQUIRE(apart.points.TryPushBack(point(250.0, 3)));
    REQUIRE(apart.points.TryPushBack(point(300.0, 4)));
    CHECK(world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { value.MergePaths(current, 0, apart); }));
    CHECK(apart.points.Size() == 2u);

    // MoveTo: 지금 경로의 마지막 점에서 찾고 지금 구간 시작부터 앞에 붙인다.
    const Vec3d first(0.0, NavLineY, 0.0);
    const Vec3d second(0.0, NavLineY + 400.0, 0.0);
    REQUIRE(MoveToLocation(world, agent, first).code ==
            PathFollowingRequestResultCode::RequestSuccessful);
    fixture.Frames(3);
    AiMoveRequest more = AiMoveRequest::ToLocation(second);
    more.startFromPreviousPath = true;
    auto merged = world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { return value.MoveTo(more); });
    REQUIRE(merged);
    CHECK(merged.Value().code == PathFollowingRequestResultCode::RequestSuccessful);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            const NavPath* path = value.Path();
            REQUIRE(path != nullptr);
            REQUIRE(path->points.Size() >= 3u);
            CHECK(Distance2D(path->points[0].location, start) < EndTolerance);
            CHECK(Distance2D(path->points[1].location, first) < EndTolerance);
            CHECK(Distance2D(path->points.Last().location, second) < EndTolerance);
            CHECK(!path->corridor.IsEmpty());
        }));
}

// 39.5절: MoveToActor — 목표가 99 cm 움직이면 다시 찾지 않고 100 cm 넘게 움직이면 다시 찾아 관찰을
// 옮긴다. 내비 바뀜 다시 찾기의 끝점은 움직인 목표다(SetWatchedPathEnd).
TEST(AiMove_MoveToActorObservesGoal) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(!BuildFloor(world, *navigation).IsNull());
    const Agent agent = SpawnAgent<AiController>(world, Vec3d(-900.0, NavLineY, 0.0));
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const Vec3d goalAt(900.0, NavLineY, 0.0);
    const ObjectHandle marker = SpawnMarker(world, goalAt);
    REQUIRE(!marker.IsNull());
    auto moved = world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { return value.MoveToActor(marker); });
    REQUIRE(moved);
    CHECK(moved.Value().code == PathFollowingRequestResultCode::RequestSuccessful);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { CHECK(value.IsObservingGoal()); }));
    const NavPathWatchId firstWatch = WatchOf(world, agent);
    REQUIRE(firstWatch != InvalidNavPathWatchId);

    REQUIRE(MoveMarker(world, marker, goalAt + Vec3d(0.0, UnderTether, 0.0)));
    fixture.Frames(ObservationFrames);
    CHECK(WatchOf(world, agent) == firstWatch);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);

    const Vec3d farther = goalAt + Vec3d(0.0, OverTether, 0.0);
    REQUIRE(MoveMarker(world, marker, farther));
    NavPathWatchId secondWatch = firstWatch;
    for (int frame = 0; frame < ObservationFrames && secondWatch == firstWatch; ++frame) {
        fixture.Frames(1);
        secondWatch = WatchOf(world, agent);
    }

    CHECK(secondWatch != firstWatch);
    CHECK(secondWatch != InvalidNavPathWatchId);
    CHECK(Distance2D(ShapeOf(world, agent).last, farther) < EndTolerance);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    CHECK(record.count == 0);

    // 거리 안에서 옮긴 목표는 내비 바뀜 다시 찾기의 끝점이 된다.
    const Vec3d nudged = farther + Vec3d(-50.0, 0.0, 0.0);
    REQUIRE(MoveMarker(world, marker, nudged));
    fixture.Frames(1);
    REQUIRE(navigation->Rebuild());
    fixture.Frames(1);
    const PathShape repathed = ShapeOf(world, agent);
    CHECK(repathed.buildSerial == navigation->AgentNavMesh(0).BuildSerial());
    CHECK(Distance2D(repathed.last, nudged) < EndTolerance);
    CHECK(WatchOf(world, agent) == secondWatch);
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
}

// 39.5절: navmesh를 다시 지으면 다시 찾기를 기다리는 동안 옛 점을 따르고(다시 찾기 상한 1 — 앞
// 관찰이 먼저) 다음 Tick 새 경로로 바꾼다. 다시 찾기 실패는 Aborted | InvalidPath다.
TEST(AiMove_RepathOnNavmeshChange) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    const ObjectHandle floor = BuildFloor(world, *navigation);
    REQUIRE(!floor.IsNull());
    const Vec3d start(-600.0, NavLineY, 0.0);
    const Vec3d end(600.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent<AiController>(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);

    // 앞 관찰(다시 찾기 대기 줄 앞)이다.
    NavPathQuery other;
    other.start = Vec3d(-600.0, 200.0, 0.0);
    other.end = Vec3d(600.0, 200.0, 0.0);
    const NavPathResult otherPath = navigation->FindPath(other);
    REQUIRE(otherPath.result == NavQueryResult::Success);
    const NavPathWatchId front =
        navigation->WatchPath(otherPath.path, NavPathWatchDelegate(), &other);
    REQUIRE(front != InvalidNavPathWatchId);

    REQUIRE(MoveToLocation(world, agent, end).code ==
            PathFollowingRequestResultCode::RequestSuccessful);
    const NavPathWatchId watch = WatchOf(world, agent);
    REQUIRE(watch != InvalidNavPathWatchId);
    fixture.Frames(3);
    const uint64 oldSerial = ShapeOf(world, agent).buildSerial;

    navigation::NavTileJobTestHooks hooks;
    hooks.maxRepathsPerTick = 1;
    HooksScope scope(hooks);
    REQUIRE(navigation->Rebuild());
    const Vec3d before = FeetOf(world, agent);
    fixture.Frames(1);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            CHECK(value.IsWaitingForRepath());
            CHECK(value.Status() == PathFollowingStatus::Moving);
        }));
    CHECK(ShapeOf(world, agent).buildSerial == oldSerial);
    fixture.Frames(1);
    CHECK(FeetOf(world, agent).x > before.x);
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [&](PathFollowingComponent& value) noexcept {
                                                 CHECK(!value.IsWaitingForRepath());
                                                 CHECK(value.PathWatchId() == watch);
                                             }));
    const PathShape repathed = ShapeOf(world, agent);
    CHECK(repathed.buildSerial == navigation->AgentNavMesh(0).BuildSerial());
    CHECK(repathed.buildSerial != oldSerial);
    CHECK(Distance2D(repathed.last, end) < EndTolerance);
    CHECK(record.count == 0);

    // 바닥을 경계 밖으로 내리고 다시 지으면 다시 찾기가 실패한다.
    CHECK(world.With<BoxComponent>(floor, [](BoxComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, SunkFloorZ));
    }));
    fixture.Frames(1);
    REQUIRE(navigation->Rebuild());
    // 다시 찾기 상한 1: 앞 관찰이 먼저 실패하고 이 경로는 다음 Tick에 실패한다(끝은 그다음
    // 경로 추종 Tick).
    for (int frame = 0; frame < RepathFailFrames && record.count == 0; ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::InvalidPath));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
    (void)navigation->UnwatchPath(front);
}

// 39.5절: link 시작 구간을 걷는 중 온 새 경로는 들고 있다가 그 구간을 벗어나면 받는다.
TEST(AiMove_RepathPostponedOnLink) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(!BuildFloor(world, *navigation).IsNull());
    const Vec3d start(-600.0, NavLineY, 0.0);
    const Vec3d end(600.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent<AiController>(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());

    NavPathQuery query;
    query.start = start;
    query.end = end;
    NavPathResult found = navigation->FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    REQUIRE(found.path.points.Size() == 2u);
    // 첫 점을 link 시작으로 표시하고 가운데 점을 넣어 link 구간 다음 구간을 만든다.
    found.path.points[0].flags |= NavPathPointOffMeshLink;
    NavPathPoint middle;
    middle.location = Vec3d(0.0, NavLineY, 0.0);
    REQUIRE(found.path.points.TryInsert(middle, 1));
    auto requested = world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            return value.RequestMove(AiMoveRequest::ToLocation(end), Move(found.path), &query);
        });
    REQUIRE(requested && requested.Value().IsValid());
    fixture.Frames(1);
    const uint64 oldSerial = ShapeOf(world, agent).buildSerial;
    REQUIRE(navigation->Rebuild());
    fixture.Frames(1);
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [](PathFollowingComponent& value) noexcept {
                                                 CHECK(value.HasStartedNavLinkMove());
                                                 CHECK(value.HasPendingPathUpdate());
                                             }));
    CHECK(ShapeOf(world, agent).buildSerial == oldSerial);

    bool applied = false;
    for (int frame = 0; frame < MaxMoveFrames && !applied; ++frame) {
        fixture.Frames(1);
        auto pending = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& value) noexcept { return value.HasPendingPathUpdate(); });
        applied = pending && !pending.Value();
    }

    REQUIRE(applied);
    CHECK(FeetOf(world, agent).x > -AgentRadius);
    const PathShape shape = ShapeOf(world, agent);
    CHECK(shape.buildSerial != oldSerial);
    CHECK(shape.buildSerial == navigation->AgentNavMesh(0).BuildSerial());
    CHECK(Distance2D(shape.last, end) < EndTolerance);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(!value.HasStartedNavLinkMove());
            const NavPath* path = value.Path();
            REQUIRE(path != nullptr);
            for (const NavPathPoint& point : path->points) {
                CHECK((point.flags & NavPathPointOffMeshLink) == 0u);
            }
        }));
}

// 39.5절: 끝 알림은 moveCompleted 이벤트 뒤 OnMoveCompleted hook이고, 그 안에서 부른 새 MoveTo가
// 이어 움직인다.
TEST(AiMove_CompletionOrderAndChainedMove) {
    CompletionLog log;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    REQUIRE(!BuildFloor(world, *navigation).IsNull());
    const Vec3d start(-300.0, NavLineY, 0.0);
    const Vec3d first(0.0, NavLineY, 0.0);
    const Vec3d second(300.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent<OrderAiController>(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    CompletionLog* const target = &log;
    CHECK(world.With<OrderAiController>(agent.ai, [&](OrderAiController& value) noexcept {
        value.log = target;
        CHECK(value.moveCompleted
                  .TryAddLambda([target](AiRequestId, PathFollowingResultCode) noexcept {
                      target->Push('E');
                  })
                  .IsOk());
    }));
    log.chain = true;
    log.chainTarget = second;
    REQUIRE(MoveToLocation(world, agent, first).code ==
            PathFollowingRequestResultCode::RequestSuccessful);
    for (int frame = 0; frame < MaxMoveFrames && log.count < 2; ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(log.count == 2u);
    CHECK(log.order[0] == 'E');
    CHECK(log.order[1] == 'H');
    CHECK(log.codes[0] == PathFollowingResultCode::Success);
    CHECK(log.chained.code == PathFollowingRequestResultCode::RequestSuccessful);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    RunUntilIdle(fixture, world, agent);
    REQUIRE(log.count == 4u);
    CHECK(log.order[2] == 'E');
    CHECK(log.order[3] == 'H');
    CHECK(log.codes[1] == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, agent), second) < AgentRadius * 2.0);
}

} // namespace gameplay_ai_move_request_tests_file
