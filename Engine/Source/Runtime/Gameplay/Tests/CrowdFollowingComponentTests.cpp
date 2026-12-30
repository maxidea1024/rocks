#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/CrowdFollowingComponent.generated.h>
#include <Gameplay/Ai/CrowdAiController.generated.h>
#include <Gameplay/Ai/CrowdAiController.h>
#include <Gameplay/Ai/CrowdFollowingComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavLink.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Navigation/NavCrowd.h>
#include <World/Navigation/NavCrowdFollowerDefaults.h>
#include <World/Navigation/NavFilterArea.h>
#include <World/Navigation/NavQueryFilter.h>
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
#include <World/Tests/ComponentEditTestSupport.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// crowd 따라가기 시험이다(Docs/Design/EngineRuntime 42.5·42.8절, CM16b2). 물리가 없는 World라
// Floating 이동은 받은 속도로 움직인다. 바닥 상자 navmesh와 World crowd(설정 기본 — 켜짐)를 쓰고,
// crowd 컴포넌트는 Pawn이 소유한다(소유 코드가 Initialize — 42.5.1절 b2 쓰임).
using namespace rocks;
namespace gameplay_crowd_following_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr float AgentRadius = 34.0f;
constexpr float AgentHalfHeight = 88.0f;
// navmesh 바닥(윗면 z = 0)과 경계 volume, 시험 줄(y — tile 다각형 변을 피한다)이다.
constexpr double FloorHalf = 1000.0;
constexpr double SlabHalfZ = 10.0;
const Vec3d VolumeScale(12.0, 12.0, 3.0);
constexpr double LineY = -137.3;
// 이동이 끝나기를 기다리는 프레임 상한이다(Floating 최대 속력 1200 cm/s — 600 cm는 30 프레임 남짓,
// crowd 가속·감속 여유).
constexpr int MaxMoveFrames = 600;
// 도착 자리 허용 거리다(기본 도착 반경 3.4 + agent 반경 × 1.1 + crowd 감속 여유).
constexpr double ArriveTolerance = 60.0;
// 긴 바닥(조각 나누기 — 통로 다각형이 15를 넘는다)의 반 길이·반 폭과 빠른 최대 속력이다.
constexpr double LongHalf = 9000.0;
constexpr double LongHalfWidth = 300.0;
const Vec3d LongVolumeScale(92.0, 4.0, 3.0);
constexpr double FastSpeed = 4000.0;
constexpr int LongMoveFrames = 1200;
// 섬 둘(부분 경로)의 안쪽 끝 x다.
constexpr double IslandInnerX = 150.0;
// 가속 추종 입력 시험 값이다.
constexpr double InputMaxSpeed = 200.0;
constexpr double InputVelocity = 100.0;
constexpr double Tolerance = 1.0e-6;
constexpr int SettleFrames = 2;
// 통로 hook 시험: 옮겨 갈 통로 번호, 넘기지 않는·넘기는 남은 통로 수(UE ShouldSwitchPathPart 경계
// 2).
constexpr usize ShortCorridorProbe = 3;
constexpr int32 ShortCorridorKeep = 3;
constexpr int32 ShortCorridorSwitch = 2;
// 마지막 조각 시작을 통로 끝에서 이만큼 앞에 둔다(마지막 조각 안 더 뒤 poly를 알릴 자리).
constexpr int64 ShortCorridorFinalMargin = 2;
// 통로 hook 시험의 바닥 반길이·경계 volume 배율이다(긴 경로 시험의 두 배 — 첫 넘김 뒤에도 조각이
// 남는 통로 길이).
constexpr double PartSwitchFloorHalf = 2.0 * LongHalf;
const Vec3d PartSwitchVolumeScale(182.0, 4.0, 3.0);
// link 조각 조정 시험: 틈 반폭, 긴 왼쪽·짧은 오른쪽 바닥 반길이, link 끝점 x·높이, 두 바닥을 덮는
// 경계 volume 가운데 x·배율(volume 기본 반크기 100 cm)이다.
constexpr double LinkGapHalf = 150.0;
constexpr double LinkLeftHalf = 2.0 * LongHalf;
constexpr double LinkRightHalf = LongHalf;
constexpr double LinkPointX = 250.0;
constexpr double LinkPointZ = 10.0;
constexpr double LinkVolumeCenterX = -LinkLeftHalf + LinkRightHalf;
const Vec3d LinkVolumeScale((LinkLeftHalf + LinkRightHalf + LinkGapHalf) / 100.0 + 2.0, 4.0, 3.0);
// custom link 시험: 틈(±150)으로 나뉜 두 바닥 가운데 x·반길이, 걷는 시작·목표 x, 기다리는 frame
// 수와 그동안 움직임 허용(cm)이다.
constexpr double CustomLinkFloorCenterX = 600.0;
constexpr double CustomLinkFloorHalf = 450.0;
constexpr double CustomLinkWalkX = 900.0;
constexpr int CustomLinkWaitFrames = 30;
constexpr double CustomLinkStillTolerance = 5.0;
// crowd 반경 상한(maxAgentRadius)을 넘는 반경이다(Navigation crowd 시험과 같은 값).
constexpr float OversizedRadius = 150.0f;
// 막힘 감지 시험 간격·표본 수다(3 프레임마다 표본).
constexpr double FastBlockInterval = 0.05;
constexpr uint32 BlockSamples = 10;
constexpr int BlockedFrames = 120;
// 제외 area volume(가운데 — 반 크기 x 150, y 400)과 그 둘레 여유(agent 반경 근처는 Detour 통로
// 다듬기 오차라 반경 절반만 본다)다.
const Vec3d ExcludedVolumeScale(1.5, 4.0, 2.0);
constexpr double ExcludedHalfX = 150.0;
constexpr double ExcludedHalfY = 400.0;
constexpr double ExcludedMargin = 17.0;
// 움직이는 목표 Actor를 옮기는 거리다.
constexpr double GoalShift = 100.0;
constexpr int PauseFrames = 20;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

double Distance2D(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
}

bool Contains(StringView text, const char* needle) noexcept {
    const usize needleBytes = strlen(needle);
    for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, needle, needleBytes) == 0) {
            return true;
        }
    }

    return false;
}

// 이 문구가 든 Warning 수다.
class CrowdWarningCounter final : public RuntimeLogSink {
public:
    explicit CrowdWarningCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && Contains(event.message, needle_)) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;

private:
    const char* needle_;
};

// 시험 동안 Manual LogSystem에 counter를 붙여 설치한다.
struct CrowdLogs {
    explicit CrowdLogs(CrowdWarningCounter& counter) noexcept : logs(allocator, MakeConfig()) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 받은 경로 추종 속도·입력을 기록하는 Floating 이동이다.
class CrowdRecordingMovement final : public FloatingPawnMovement {
    ROCKS_NATIVE_TYPE(CrowdRecordingMovement, FloatingPawnMovement, 0x3c9a51e7f08d24b6ull,
                      0xa71e2d4c95b3f860ull)

public:
    explicit CrowdRecordingMovement(Allocator& allocator) noexcept
        : FloatingPawnMovement(allocator) {
    }

    void RequestDirectMove(const Vec3d& moveVelocity, bool forceMaxSpeed) noexcept override {
        ++directMoves;
        lastVelocity = moveVelocity;
        FloatingPawnMovement::RequestDirectMove(moveVelocity, forceMaxSpeed);
    }

    void RequestPathMove(const Vec3d& moveInput) noexcept override {
        ++pathMoves;
        lastInput = moveInput;
        FloatingPawnMovement::RequestPathMove(moveInput);
    }

    // 참이면 떨어지는 캐릭터처럼 보인다(UE IsFalling).
    bool IsFalling() const noexcept override {
        return falling;
    }

    bool falling = false;
    int32 directMoves = 0;
    int32 pathMoves = 0;
    Vec3d lastVelocity;
    Vec3d lastInput;
};

// Pawn을 조종하는 시험 Controller다. Floating 이동은 로컬 Controller가 조종하고 경로를 따른다고
// 할 때만 받은 속도를 그대로 쓴다(UE IsFollowingAPath — crowd AI 컨트롤러는 CM16b3). follower가
// Idle이 아니면 경로를 따른다.
class CrowdTestController final : public Controller {
    ROCKS_NATIVE_TYPE(CrowdTestController, Controller, 0x2f6c0a9e71b4d583ull, 0xc4805d3e9a17f26bull)

public:
    explicit CrowdTestController(Allocator& allocator) noexcept : Controller(allocator) {
    }

    bool IsFollowingAPath() const noexcept override {
        if (follower.IsNull() || !HasWorld()) {
            return false;
        }

        auto status = GetWorld().With<PathFollowingComponent>(
            follower, [](PathFollowingComponent& value) noexcept { return value.Status(); });
        return status && status.Value() != PathFollowingStatus::Idle;
    }

    ObjectHandle follower;
};

// capsule 뿌리와 기록 이동을 가진 Pawn이다(AI 빙의 없음).
class CrowdCapsulePawn final : public Pawn {
    ROCKS_NATIVE_TYPE(CrowdCapsulePawn, Pawn, 0x8e15b2c7a4d0f936ull, 0x5d27f8a0c1e94b63ull)

public:
    explicit CrowdCapsulePawn(Allocator& allocator) noexcept : Pawn(allocator) {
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

        auto movement = GetWorld().AddComponent<CrowdRecordingMovement>(Handle());
        return movement ? Result<void>::Success() : Result<void>::Failure(movement.Error());
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterCrowdTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<CrowdRecordingMovement>(types);
    if (registered) {
        registered = RegisterOne<CrowdCapsulePawn>(types);
    }

    if (registered) {
        registered = RegisterOne<CrowdTestController>(types);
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
        config.registerTypes = &RegisterCrowdTestTypes;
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

// 바닥 상자(가운데 center, 반 크기 half)를 둔다.
void SpawnFloor(World& world, const Vec3d& center, const Vec3d& half) noexcept {
    auto floor = world.SpawnActor<Actor>();
    REQUIRE(floor);
    auto box = world.AddComponent<BoxComponent>(floor.Value());
    REQUIRE(box);
    CHECK(world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.SetBoxExtent(half).IsOk() &&
               value.SetRelativeLocation(center - Vec3d(0.0, 0.0, half.z)).IsOk();
    }));
    CHECK(world.With<Actor>(
        floor.Value(), [&](Actor& actor) noexcept { return actor.SetRootComponent(box.Value()); }));
}

// 바닥들과 경계 volume을 두고 navmesh를 짓는다(crowd가 다음 Tick에 만들어진다).
NavigationWorldSubsystem* BuildNavmesh(World& world, const Vec3d& volumeScale) noexcept {
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    if (navigation == nullptr) {
        return nullptr;
    }

    auto volume = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), volumeScale)));
    if (!volume || !navigation->Rebuild()) {
        return nullptr;
    }

    return navigation;
}

NavigationWorldSubsystem* BuildFloorNavmesh(World& world) noexcept {
    SpawnFloor(world, Vec3d(), Vec3d(FloorHalf, FloorHalf, SlabHalfZ));
    return BuildNavmesh(world, VolumeScale);
}

// crowd Pawn 한 벌이다(Pawn 소유 crowd 컴포넌트).
struct Walker {
    ObjectHandle pawn;
    ObjectHandle movement;
    ObjectHandle crowd;
};

// feet에 선 crowd Pawn이다. withController면 시험 Controller가 조종한다(이동하려면 필요하다).
Walker SpawnWalker(World& world, const Vec3d& feet, bool withController = true) noexcept {
    Walker walker;
    const Vec3d at = feet + Vec3d(0.0, 0.0, static_cast<double>(AgentHalfHeight));
    auto spawned = world.SpawnActor<CrowdCapsulePawn>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    if (!spawned) {
        return walker;
    }

    walker.pawn = spawned.Value();
    auto movement = world.With<Pawn>(
        walker.pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    walker.movement = movement ? movement.Value() : ObjectHandle{};
    auto crowd = world.AddComponent<CrowdFollowingComponent>(walker.pawn);
    walker.crowd = crowd ? crowd.Value() : ObjectHandle{};
    if (withController && !walker.crowd.IsNull()) {
        auto controller = world.SpawnActor<CrowdTestController>();
        if (controller) {
            CHECK(world.With<CrowdTestController>(controller.Value(),
                                                  [&](CrowdTestController& value) noexcept {
                                                      value.follower = walker.crowd;
                                                      return value.Possess(walker.pawn).IsOk();
                                                  }));
        }
    }

    return walker;
}

template <class Function>
auto WithCrowd(World& world, const Walker& walker, Function&& function) noexcept {
    return world.With<CrowdFollowingComponent>(walker.crowd, function);
}

void Initialize(World& world, const Walker& walker) noexcept {
    CHECK(WithCrowd(world, walker,
                    [](CrowdFollowingComponent& value) noexcept { value.Initialize(); }));
}

// 끝난 요청 기록이다(requestFinished 구독).
struct FinishRecord {
    int32 count = 0;
    PathFollowingResult last;
};

void Record(World& world, const Walker& walker, FinishRecord& record) noexcept {
    FinishRecord* const target = &record;
    CHECK(WithCrowd(world, walker, [target](CrowdFollowingComponent& value) noexcept {
        CHECK(value.requestFinished
                  .TryAddLambda([target](AiRequestId, const PathFollowingResult& result) noexcept {
                      target->last = result;
                      ++target->count;
                  })
                  .IsOk());
    }));
}

// crowd 질의(OnPathfindingQuery)로 찾은 경로다.
NavPath FindCrowdPath(World& world, NavigationWorldSubsystem& navigation, const Walker& walker,
                      const Vec3d& from, const Vec3d& to, bool* partial = nullptr) noexcept {
    NavPathQuery query;
    query.start = from;
    query.end = to;
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.OnPathfindingQuery(query);
    }));
    NavPathResult found = navigation.FindPath(query);
    CHECK(found.result == NavQueryResult::Success);
    if (partial != nullptr) {
        *partial = found.partial;
    }

    return Move(found.path);
}

AiRequestId Request(World& world, const Walker& walker, const Vec3d& goal, NavPath&& path,
                    const NavPathQuery* repath = nullptr) noexcept {
    auto id = WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        return value.RequestMove(AiMoveRequest::ToLocation(goal), Move(path), repath);
    });
    return id ? id.Value() : AiRequestId::Invalid();
}

// walker의 capsule 반경을 바꾼다(crowd 반경 상한을 넘겨 거부시킨다).
void ResizeCapsule(World& world, const Walker& walker, float radius) noexcept {
    auto root =
        world.With<Actor>(walker.pawn, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    CHECK(world.With<CapsuleComponent>(root.Value(), [&](CapsuleComponent& capsule) noexcept {
        return capsule.SetCapsuleSize(radius, AgentHalfHeight).IsOk();
    }));
}

PathFollowingStatus StatusOf(World& world, const Walker& walker) noexcept {
    auto status = WithCrowd(world, walker,
                            [](CrowdFollowingComponent& value) noexcept { return value.Status(); });
    return status ? status.Value() : PathFollowingStatus::Idle;
}

Vec3d FeetOf(World& world, const Walker& walker) noexcept {
    auto feet = world.With<NavMovementComponent>(
        walker.movement, [](NavMovementComponent& value) noexcept { return value.FeetLocation(); });
    return feet && feet.Value().HasValue() ? feet.Value().Value() : Vec3d();
}

// 기록 이동의 값 사본이다.
struct MovementRecord {
    int32 directMoves = 0;
    int32 pathMoves = 0;
    Vec3d lastInput;
};

MovementRecord MovementOf(World& world, const Walker& walker) noexcept {
    auto movement = world.With<CrowdRecordingMovement>(
        walker.movement, [](CrowdRecordingMovement& value) noexcept {
            return MovementRecord{value.directMoves, value.pathMoves, value.lastInput};
        });
    CHECK(movement);
    return movement ? movement.Value() : MovementRecord{};
}

uint32 CrowdAgentCount(World& world) noexcept {
    NavigationSystem* const navigation = world.GetNavigationSystem();
    NavCrowd* const crowd = navigation != nullptr ? navigation->Crowd() : nullptr;
    return crowd != nullptr ? crowd->AgentCount() : 0;
}

// Idle이 될 때까지 프레임을 돌린다. 돌린 프레임 수(상한이면 상한)다.
int RunUntilIdle(Fixture& fixture, World& world, const Walker& walker,
                 int limit = MaxMoveFrames) noexcept {
    for (int frame = 1; frame <= limit; ++frame) {
        fixture.Frames(1);
        if (StatusOf(world, walker) == PathFollowingStatus::Idle) {
            return frame;
        }
    }

    return limit;
}

NavPath MakeDirectPath(Allocator& allocator, std::initializer_list<Vec3d> points) noexcept {
    NavPath path(allocator);
    for (const Vec3d& point : points) {
        NavPathPoint value;
        value.location = point;
        CHECK(path.points.TryPushBack(value));
    }

    return path;
}

} // namespace

// 42.5.3절: 필드 기본값은 World NavCrowdFollowerDefaults와 UE 생성자 값이고 매개변수 표지도 같다.
TEST(CrowdFollowing_DefaultsMatchFollowerDefaults) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Walker walker = SpawnWalker(world, Vec3d(0.0, LineY, 0.0));
    REQUIRE(!walker.crowd.IsNull());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.CrowdSimulation() == CrowdSimulationState::Enabled);
        CHECK(!value.CrowdAffectFallingVelocity() && value.CrowdRotateToVelocity());
        CHECK(value.CrowdReplanOnResume());
        CHECK(!value.CrowdAnticipateTurns() && value.CrowdObstacleAvoidance());
        CHECK(!value.CrowdSeparation() && value.CrowdOptimizeVisibility());
        CHECK(value.CrowdOptimizeTopology() && value.CrowdSlowdownAtGoal());
        const NavCrowdAgentParams params = value.CrowdParams();
        const NavCrowdAgentParams expected = NavCrowdFollowerDefaults::Params();
        CHECK(params.simulation == NavCrowdSimulation::Enabled);
        CHECK(params.updateFlags == expected.updateFlags);
        CHECK(params.collisionQueryRange == expected.collisionQueryRange);
        CHECK(params.pathOptimizationRange == expected.pathOptimizationRange);
        CHECK(params.separationWeight == expected.separationWeight);
        CHECK(params.avoidanceRangeMultiplier == expected.avoidanceRangeMultiplier);
        CHECK(params.avoidanceQuality == expected.avoidanceQuality);
        // 등록 전은 crowd 밖이다.
        CHECK(!value.IsCrowdRegistered());
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Disabled);
    }));
}

// 42.5.4절·차이 22: Initialize가 등록하고 Cleanup이 풀며(필드는 그대로) 다시 Initialize하면 다시
// 등록한다. 컴포넌트 파괴도 등록을 푼다.
TEST(CrowdFollowing_InitializeCleanupRegistration) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloorNavmesh(world) != nullptr);
    fixture.Frames(SettleFrames);
    const uint32 baseline = CrowdAgentCount(world);
    const Walker walker = SpawnWalker(world, Vec3d(0.0, LineY, 0.0));
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    CHECK(CrowdAgentCount(world) == baseline + 1);
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.IsCrowdRegistered());
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Enabled);
        CHECK(value.NavMovement() != ObjectHandle{});
        value.Cleanup();
        CHECK(!value.IsCrowdRegistered());
        CHECK(value.CrowdSimulation() == CrowdSimulationState::Enabled);
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Disabled);
        value.Initialize();
        CHECK(value.IsCrowdRegistered());
    }));
    CHECK(CrowdAgentCount(world) == baseline + 1);
    REQUIRE(world.DestroyComponent(walker.crowd));
    fixture.Frames(1);
    CHECK(CrowdAgentCount(world) == baseline);
}

// 42.5.4절·ERD147: crowd가 없는 Game World는 실효 Disabled이고 Warning은 컴포넌트마다 한 번이다.
TEST(CrowdFollowing_NoCrowdWarnsOnce) {
    CrowdWarningCounter counter("found no navigation crowd");
    CrowdLogs logs(counter);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    // Game World는 Preview World를 시작하기 전에 끝낸다(engine 하나씩).
    {
        Fixture fixture(false);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        const Walker walker = SpawnWalker(world, Vec3d());
        REQUIRE(!walker.crowd.IsNull());
        Initialize(world, walker);
        CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
            CHECK(!value.IsCrowdRegistered());
            CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Disabled);
            value.Cleanup();
            value.Initialize();
        }));
        logs.Pump();
        CHECK(counter.warnings == 1);
    }

    // Preview World는 crowd가 없어도 조용하다(navigation이 없는 것이 정상이다).
    Fixture preview(false);
    preview.game.defaultMap.kind = WorldKind::Preview;
    REQUIRE(preview.Start());
    World& previewWorld = preview.Current();
    REQUIRE(previewWorld.Kind() == WorldKind::Preview);
    const Walker previewWalker = SpawnWalker(previewWorld, Vec3d());
    REQUIRE(!previewWalker.crowd.IsNull());
    Initialize(previewWorld, previewWalker);
    CHECK(WithCrowd(previewWorld, previewWalker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(!value.IsCrowdRegistered());
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Disabled);
    }));
    logs.Pump();
    CHECK(counter.warnings == 1);
}

// 42.5.4절: Idle에서 상태 전환은 등록·해제와 매개변수를 바꾸고, 이동 중이면 Busy다(차이 17).
TEST(CrowdFollowing_SimulationStateTransitions) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Walker walker = SpawnWalker(world, Vec3d(-300.0, LineY, 0.0));
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.SetCrowdSimulationState(CrowdSimulationState::ObstacleOnly));
        CHECK(value.IsCrowdRegistered());
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::ObstacleOnly);
        const NavCrowdAgentParams obstacle = value.CrowdParams();
        CHECK(obstacle.simulation == NavCrowdSimulation::ObstacleOnly);
        CHECK(obstacle.updateFlags == NavCrowdUpdateFlags::None);
        CHECK(value.SetCrowdSimulationState(CrowdSimulationState::Disabled));
        CHECK(!value.IsCrowdRegistered());
        CHECK(value.SetCrowdSimulationState(CrowdSimulationState::Enabled));
        CHECK(value.IsCrowdRegistered());
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Enabled);
    }));
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, Vec3d(-300.0, LineY, 0.0),
                                 Vec3d(300.0, LineY, 0.0));
    REQUIRE(Request(world, walker, Vec3d(300.0, LineY, 0.0), Move(path)).IsValid());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        const Result<void> busy = value.SetCrowdSimulationState(CrowdSimulationState::Disabled);
        CHECK(!busy && busy.Error() == ErrorCode::Busy);
        CHECK(value.CrowdSimulation() == CrowdSimulationState::Enabled);
    }));
}

// 42.5.4절: 조향 멈춤은 앞서 꺾기·회피·분리·위상 최적화를 빼고 가시 최적화·목표 감속은 남긴다.
TEST(CrowdFollowing_SuspendedSteeringFlags) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Walker walker = SpawnWalker(world, Vec3d());
    REQUIRE(!walker.crowd.IsNull());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        value.SetCrowdAnticipateTurns(true);
        value.SetCrowdSeparation(true);
        const NavCrowdUpdateFlags all = value.CrowdParams().updateFlags;
        CHECK(HasNavCrowdUpdateFlag(all, NavCrowdUpdateFlags::AnticipateTurns));
        CHECK(HasNavCrowdUpdateFlag(all, NavCrowdUpdateFlags::Separation));
        value.SuspendCrowdSteering(true);
        CHECK(value.IsCrowdSteeringSuspended());
        const NavCrowdUpdateFlags suspended = value.CrowdParams().updateFlags;
        CHECK(suspended ==
              (NavCrowdUpdateFlags::OptimizeVisibility | NavCrowdUpdateFlags::SlowdownAtGoal));
    }));
}

// 42.5.3절·차이 16: 수치 setter는 비유한·음수를 InvalidArgument로 거부하고 값을 그대로 둔다.
TEST(CrowdFollowing_SetterValidation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Walker walker = SpawnWalker(world, Vec3d());
    REQUIRE(!walker.crowd.IsNull());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        float infinite = NumericLimits<float>::Max();
        infinite *= 2.0f;
        CHECK(value.SetCrowdSeparationWeight(-1.0f).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCrowdCollisionQueryRange(infinite).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCrowdPathOptimizationRange(-0.5f).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCrowdAvoidanceRangeMultiplier(-infinite).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.CrowdSeparationWeight() == NavCrowdFollowerDefaults::SeparationWeight);
        CHECK(value.CrowdCollisionQueryRange() == NavCrowdFollowerDefaults::CollisionQueryRange);
        CHECK(value.SetCrowdCollisionQueryRange(250.0f));
        CHECK(value.CrowdParams().collisionQueryRange == 250.0f);
        value.SetCrowdAvoidanceQuality(NavCrowdAvoidanceQuality::High);
        CHECK(value.CrowdParams().avoidanceQuality == NavCrowdAvoidanceQuality::High);
    }));
}

// 42.5.5절: Enabled면 경로 찾기 질의가 string pulling을 생략하고, Disabled면 그대로다.
TEST(CrowdFollowing_PathfindingQuerySkipsStringPulling) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloorNavmesh(world) != nullptr);
    fixture.Frames(SettleFrames);
    const Walker walker = SpawnWalker(world, Vec3d(0.0, LineY, 0.0));
    REQUIRE(!walker.crowd.IsNull());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        NavPathQuery before;
        value.OnPathfindingQuery(before);
        CHECK(!before.skipStringPulling);
        value.Initialize();
        NavPathQuery enabled;
        value.OnPathfindingQuery(enabled);
        CHECK(enabled.skipStringPulling);
    }));
}

// 42.5.5절: crowd가 navmesh 경로를 따라 끝에 닿아 Success로 끝난다(속도는 RequestDirectMove).
TEST(CrowdFollowing_FollowsNavmeshPathToGoal) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    CHECK(path.points.Size() == 2u);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.IsFinalPathPart());
        CHECK(!value.IsUpdatingDirectMoveVelocity());
        CHECK(value.CrowdAgentMoveDirection().IsNearlyZero(Tolerance));
    }));
    const int frames = RunUntilIdle(fixture, world, walker);
    CHECK(frames < MaxMoveFrames);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
    CHECK(MovementOf(world, walker).directMoves > 0);
}

// 42.5.5절: 직선 경로(통로 빈)는 crowd에 방향만 주고 끝까지 간다.
TEST(CrowdFollowing_DirectPathMovesByDirection) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloorNavmesh(world) != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    REQUIRE(
        Request(world, walker, goal, MakeDirectPath(fixture.allocator, {start, goal})).IsValid());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.IsUpdatingDirectMoveVelocity() && value.IsFinalPathPart());
        CHECK(Near(value.CrowdAgentMoveDirection().x, 1.0, 1.0e-3));
        CHECK(Near(value.CurrentDirection().x, 1.0, 1.0e-3));
    }));
    RunUntilIdle(fixture, world, walker);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
}

// 42.5.5절: Disabled면 부모 경로 추종 그대로 끝에 닿는다(crowd 등록 없음).
TEST(CrowdFollowing_DisabledUsesParentFollowing) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.SetCrowdSimulationState(CrowdSimulationState::Disabled));
        value.Initialize();
        CHECK(!value.IsCrowdRegistered());
    }));
    Record(world, walker, record);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    RunUntilIdle(fixture, world, walker);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
}

// 42.5.5절: Pause는 crowd agent를 멈추고 Resume은 잇는다. Abort는 crowd 목표를 지우고 Idle이다.
TEST(CrowdFollowing_PauseResumeAbort) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-600.0, LineY, 0.0);
    const Vec3d goal(600.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    fixture.Frames(PauseFrames);
    CHECK(WithCrowd(world, walker,
                    [](CrowdFollowingComponent& value) noexcept { value.PauseMove(); }));
    CHECK(StatusOf(world, walker) == PathFollowingStatus::Paused);
    fixture.Frames(SettleFrames);
    const Vec3d paused = FeetOf(world, walker);
    fixture.Frames(PauseFrames);
    CHECK(Distance2D(FeetOf(world, walker), paused) < 1.0);
    CHECK(paused.x > start.x + 1.0);
    CHECK(WithCrowd(world, walker,
                    [](CrowdFollowingComponent& value) noexcept { value.ResumeMove(); }));
    CHECK(StatusOf(world, walker) == PathFollowingStatus::Moving);
    fixture.Frames(PauseFrames);
    CHECK(FeetOf(world, walker).x > paused.x + 1.0);
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        value.AbortMove({}, PathFollowingResultFlags::None);
    }));
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(StatusOf(world, walker) == PathFollowingStatus::Idle);
    fixture.Frames(SettleFrames);
    const Vec3d aborted = FeetOf(world, walker);
    fixture.Frames(PauseFrames);
    CHECK(Distance2D(FeetOf(world, walker), aborted) < 1.0);
}

// 42.5.4절: 가속 추종이면 입력 = 방향 × clamp(속력 / 최대 속력), 최대 속력 0이면 입력 0이다(L-1).
TEST(CrowdFollowing_AccelerationInputScale) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    CHECK(world.With<CrowdRecordingMovement>(
        walker.movement, [](CrowdRecordingMovement& value) noexcept {
            NavMovementProperties properties = value.GetNavMovementProperties();
            properties.useAccelerationForPaths = true;
            CHECK(value.SetNavMovementProperties(properties));
            CHECK(value.SetMaxSpeed(InputMaxSpeed));
        }));
    Initialize(world, walker);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    const Vec3d velocity(InputVelocity, 0.0, 0.0);
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.ApplyCrowdVelocity(velocity, goal, false, false);
    }));
    CHECK(Near(MovementOf(world, walker).lastInput.x, InputVelocity / InputMaxSpeed, 1.0e-9));
    CHECK(world.With<CrowdRecordingMovement>(
        walker.movement,
        [](CrowdRecordingMovement& value) noexcept { CHECK(value.SetMaxSpeed(0.0)); }));
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.ApplyCrowdVelocity(velocity, goal, false, false);
    }));
    CHECK(MovementOf(world, walker).lastInput.IsNearlyZero(Tolerance));
}

// 42.5.3절·ERD146: 회피 그룹은 이동의 IRvoAvoidance에서만 온다 — Floating 이동은 그 접점이 없어
// 그룹이 모두 0이고(UE GetAvoidanceGroup), crowd는 서로를 피하지 않는다(UE와 같다). 마주 걷는 두
// agent가 각자 끝에 닿는다(회피는 CrowdCharacterAvoidanceTests의 Character 장면 — 42.21절).
TEST(CrowdFollowing_TwoAgentsReachOppositeGoals) {
    FinishRecord recordA;
    FinishRecord recordB;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d left(-400.0, LineY, 0.0);
    const Vec3d right(400.0, LineY, 0.0);
    const Walker a = SpawnWalker(world, left);
    const Walker b = SpawnWalker(world, right);
    REQUIRE(!a.crowd.IsNull() && !b.crowd.IsNull());
    Initialize(world, a);
    Initialize(world, b);
    Record(world, a, recordA);
    Record(world, b, recordB);
    fixture.Frames(1);
    NavPath pathA = FindCrowdPath(world, *navigation, a, left, right);
    NavPath pathB = FindCrowdPath(world, *navigation, b, right, left);
    REQUIRE(Request(world, a, right, Move(pathA)).IsValid());
    REQUIRE(Request(world, b, left, Move(pathB)).IsValid());
    CHECK(WithCrowd(world, a, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.AvoidanceGroup() == 0 && value.GroupsToAvoid() == 0);
        CHECK(value.GroupsToIgnore() == 0);
        // 접점이 없으면 setter는 아무것도 하지 않는다.
        value.SetAvoidanceGroup(1);
        CHECK(value.AvoidanceGroup() == 0);
    }));
    for (int frame = 0; frame < MaxMoveFrames && (recordA.count == 0 || recordB.count == 0);
         ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(recordA.count == 1);
    REQUIRE(recordB.count == 1);
    CHECK(recordA.last.code == PathFollowingResultCode::Success);
    CHECK(recordB.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, a), right) < ArriveTolerance);
    CHECK(Distance2D(FeetOf(world, b), left) < ArriveTolerance);
}

// 42.5.5절: Moving이면 move focus는 agent 앞 crowd 이동 방향(2D)이고 strafe면 부모다.
TEST(CrowdFollowing_MoveFocusFollowsMoveDirection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-600.0, LineY, 0.0);
    const Vec3d goal(600.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    fixture.Frames(PauseFrames);
    auto location =
        world.With<Actor>(walker.pawn, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    REQUIRE(location);
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        const Vec3d direction = value.CrowdAgentMoveDirection();
        REQUIRE(!direction.IsNearlyZero(math::KindaSmallNumber<double>));
        const Vec3d flat = component_checks::SafeNormal(Vec3d(direction.x, direction.y, 0.0));
        const Optional<Vec3d> focus = value.MoveFocus(false);
        REQUIRE(focus.HasValue());
        CHECK(
            (focus.Value() - (location.Value() + flat * PathFollowingComponent::MoveFocusDistance))
                .IsNearlyZero(1.0e-6));
        const Optional<Vec3d> strafe = value.MoveFocus(true);
        REQUIRE(strafe.HasValue());
        CHECK(value.CurrentTargetLocation().HasValue());
    }));
}

// 42.5.5절 M-1·42.18절: 부분 경로의 마지막 조각 목적지는 끝 다각형 위 요청 끝점에 가장 가까운
// 점이고, 그 점에 닿아 Success다.
TEST(CrowdFollowing_PartialPathFinalPart) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    SpawnFloor(world, Vec3d(-(IslandInnerX + FloorHalf) * 0.5, 0.0, 0.0),
               Vec3d((FloorHalf - IslandInnerX) * 0.5, FloorHalf, SlabHalfZ));
    SpawnFloor(world, Vec3d((IslandInnerX + FloorHalf) * 0.5, 0.0, 0.0),
               Vec3d((FloorHalf - IslandInnerX) * 0.5, FloorHalf, SlabHalfZ));
    NavigationWorldSubsystem* const navigation = BuildNavmesh(world, VolumeScale);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-600.0, LineY, 0.0);
    const Vec3d goal(600.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    bool partial = false;
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal, &partial);
    REQUIRE(partial);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    Vec3d destination;
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        CHECK(value.IsFinalPathPart() && value.HasPartialPath());
        REQUIRE(value.CurrentTargetLocation().HasValue());
        destination = value.CurrentTargetLocation().Value();
    }));
    CHECK(destination.x < -IslandInnerX + 1.0);
    RunUntilIdle(fixture, world, walker);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), destination) < ArriveTolerance);
}

// 42.5.5절: 통로가 조각 크기(15)보다 길면 조각으로 넘기고, 다음 조각으로 넘어가며 끝에 닿는다.
TEST(CrowdFollowing_SplitsLongPathIntoParts) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    SpawnFloor(world, Vec3d(), Vec3d(LongHalf, LongHalfWidth, SlabHalfZ));
    NavigationWorldSubsystem* const navigation = BuildNavmesh(world, LongVolumeScale);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-LongHalf + 300.0, LineY, 0.0);
    const Vec3d goal(LongHalf - 300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    CHECK(world.With<CrowdRecordingMovement>(
        walker.movement,
        [](CrowdRecordingMovement& value) noexcept { CHECK(value.SetMaxSpeed(FastSpeed)); }));
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    const usize corridor = path.corridor.Size();
    REQUIRE(corridor > static_cast<usize>(CrowdFollowingComponent::CrowdPathPartSize) + 1u);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(!value.IsFinalPathPart());
        CHECK(value.PathPartStartIndex() == 0);
    }));
    int64 furthestStart = 0;
    bool sawFinal = false;
    for (int frame = 0; frame < LongMoveFrames && record.count == 0; ++frame) {
        fixture.Frames(1);
        if (record.count != 0) {
            break;
        }

        CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
            furthestStart = math::Max(furthestStart, value.PathPartStartIndex());
            sawFinal = sawFinal || value.IsFinalPathPart();
        }));
    }

    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(furthestStart > 0);
    CHECK(sawFinal);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
}

// 42.5.4절: crowd가 알리는 poly 바뀜(OnCrowdPolyChanged)은 통로에서 마지막 poly 번호를 옮기고, 남은
// 통로가 둘 이하이고 마지막 조각이 아니면 다음 조각으로 넘긴다(UE ShouldSwitchPathPart). 마지막
// 조각이면 넘기지 않는다. 판정 논리만 본다 — frame을 돌리지 않고 hook을 직접 부르며 남은 통로 수도
// 시험이 준다(실제 crowd는 넘김 뒤 새 조각 통로로 그 수를 다시 센다).
TEST(CrowdFollowing_ShortCorridorSwitchesPart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    SpawnFloor(world, Vec3d(), Vec3d(PartSwitchFloorHalf, LongHalfWidth, SlabHalfZ));
    NavigationWorldSubsystem* const navigation = BuildNavmesh(world, PartSwitchVolumeScale);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-PartSwitchFloorHalf + 300.0, LineY, 0.0);
    const Vec3d goal(PartSwitchFloorHalf - 300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    const usize corridor = path.corridor.Size();
    constexpr usize partSize = static_cast<usize>(CrowdFollowingComponent::CrowdPathPartSize);
    // 첫 넘김(ShortCorridorProbe에서 시작) 뒤에도 마지막 조각이 아닌 길이다(반복 넘김을 본다).
    REQUIRE(corridor > ShortCorridorProbe + partSize + 1u);
    const int64 last = static_cast<int64>(corridor) - 1;
    Array<NavPolyRef> polys(fixture.allocator);
    REQUIRE(polys.TryAppend(path.corridor.View()));
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    struct PartState {
        bool final = false;
        int64 start = 0;
        int64 lastPoly = 0;
        PathFollowingStatus status = PathFollowingStatus::Idle;
    };
    auto state = [&]() noexcept {
        auto read = WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
            return PartState{value.IsFinalPathPart(), value.PathPartStartIndex(),
                             value.LastPathPolyIndex(), value.Status()};
        });
        return read ? read.Value() : PartState{};
    };
    auto notify = [&](int64 index, int32 remaining) noexcept {
        CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
            value.OnCrowdPolyChanged(polys[static_cast<usize>(index)], polys[0], remaining);
        }));
    };
    REQUIRE(!state().final);
    REQUIRE(state().start == 0);

    // 남은 통로 셋 — 번호만 옮기고 조각은 그대로다.
    notify(static_cast<int64>(ShortCorridorProbe), ShortCorridorKeep);
    CHECK(state().lastPoly == static_cast<int64>(ShortCorridorProbe));
    CHECK(state().start == 0);
    // 남은 통로 둘 — 다음 조각으로 넘긴다(새 조각은 그 poly에서 시작한다).
    notify(static_cast<int64>(ShortCorridorProbe), ShortCorridorSwitch);
    CHECK(state().start == static_cast<int64>(ShortCorridorProbe));
    REQUIRE(!state().final);

    // 조각마다 끝 근처 poly(마지막 조각 시작이 끝에서 둘 앞이 되게 자름)를 알리면 시작이 늘며
    // 마지막 조각에 닿는다.
    for (usize guard = 0; guard < corridor && !state().final; ++guard) {
        const int64 before = state().start;
        const int64 target =
            math::Min(before + static_cast<int64>(partSize), last - ShortCorridorFinalMargin);
        notify(target, ShortCorridorSwitch);
        CHECK(state().start > before);
    }

    REQUIRE(state().final);
    REQUIRE(state().status == PathFollowingStatus::Moving);
    // 마지막 조각 안 더 뒤 poly — 관문이 없으면 그 poly에서 조각을 다시 걸어 시작이 바뀐다.
    const int64 finalStart = state().start;
    REQUIRE(finalStart < last - 1);
    notify(last - 1, ShortCorridorSwitch);
    CHECK(state().lastPoly == last - 1);
    CHECK(state().start == finalStart);
}

// 42.5.4절: 조각을 걸 때 link 앞뒤를 고친다(UE SetMoveSegment) — 조각 끝이 link면 끝 − 1, 끝 바로
// 앞이 link면 끝 − 2(목표는 그 poly 중심), 조각 시작이 link면 시작 − 1. 긴 왼쪽 바닥과 짧은 오른쪽
// 바닥 사이 틈을 link가 건너 통로 L번이 link다. hook을 직접 불러 조각 시작을 L − 15, L − 14, L로
// 옮긴다(통로 hook 시험과 같은 방식 — 판정 논리만 본다).
TEST(CrowdFollowing_LinkAdjustsPartEnds) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    SpawnFloor(world, Vec3d(-LinkGapHalf - LinkLeftHalf, 0.0, 0.0),
               Vec3d(LinkLeftHalf, LongHalfWidth, SlabHalfZ));
    SpawnFloor(world, Vec3d(LinkGapHalf + LinkRightHalf, 0.0, 0.0),
               Vec3d(LinkRightHalf, LongHalfWidth, SlabHalfZ));
    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    auto linkComponent = world.With<NavLinkProxy>(
        proxy.Value(), [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    REQUIRE(linkComponent);
    NavLink gap;
    gap.left = Vec3d(-LinkPointX, LineY, LinkPointZ);
    gap.right = Vec3d(LinkPointX, LineY, LinkPointZ);
    gap.maxFallDownLength = 0.0;
    REQUIRE(
        world.With<NavLinkComponent>(linkComponent.Value(), [&](NavLinkComponent& value) noexcept {
            return value.SetLinks(Span<const NavLink>(&gap, 1)).IsOk();
        }));
    auto volume = world.SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(LinkVolumeCenterX, 0.0, 0.0), LinkVolumeScale)));
    REQUIRE(volume);
    fixture.Frames(SettleFrames);
    REQUIRE(navigation->Rebuild());
    fixture.Frames(SettleFrames);

    const Vec3d start(-LinkGapHalf - 2.0 * LinkLeftHalf + 300.0, LineY, 0.0);
    const Vec3d goal(LinkGapHalf + LinkRightHalf, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    const uint32 agentIndex = path.agentIndex;
    const int64 last = static_cast<int64>(path.corridor.Size()) - 1;
    int64 link = -1;
    for (int64 index = 0; index <= last && link < 0; ++index) {
        Vec3d linkStart;
        Vec3d linkEnd;
        if (navigation->LinkEndPoints(agentIndex, path.corridor[static_cast<usize>(index)],
                                      linkStart, linkEnd)) {
            link = index;
        }
    }

    constexpr int64 partSize = CrowdFollowingComponent::CrowdPathPartSize;
    // 조각 시작 L − 15가 0 이상이고, L + 1 조각 끝이 마지막이 아니다.
    REQUIRE(link >= partSize);
    REQUIRE(link + 2 < last);
    Array<NavPolyRef> polys(fixture.allocator);
    REQUIRE(polys.TryAppend(path.corridor.View()));
    auto centerOf = [&](int64 index) noexcept {
        Result<Vec3d> center = navigation->PolyCenter(agentIndex, polys[static_cast<usize>(index)]);
        CHECK(center);
        return center ? center.Value() : Vec3d();
    };
    const Vec3d beforeLink = centerOf(link - 1);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    auto partTarget = [&]() noexcept {
        auto target = WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
            return value.CurrentTargetLocation();
        });
        return target && target.Value().HasValue() ? target.Value().Value() : Vec3d();
    };
    auto partStart = [&]() noexcept {
        auto read = WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
            return value.PathPartStartIndex();
        });
        return read ? read.Value() : int64{-1};
    };
    auto switchAt = [&](int64 index) noexcept {
        CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
            value.OnCrowdPolyChanged(polys[static_cast<usize>(index)], polys[0],
                                     ShortCorridorSwitch);
        }));
    };

    // 끝이 link(L) — 끝 − 1, 목표는 L − 1 중심.
    switchAt(link - partSize);
    CHECK(partStart() == link - partSize);
    CHECK(partTarget().Equals(beforeLink, Tolerance));
    // 끝 바로 앞이 link(끝 L + 1) — 끝 − 2, 목표는 L − 1 중심.
    switchAt(link - partSize + 1);
    CHECK(partStart() == link - partSize + 1);
    CHECK(partTarget().Equals(beforeLink, Tolerance));
    // 시작이 link — 시작 − 1.
    switchAt(link);
    CHECK(partStart() == link - 1);
}

// 42.5.4절: crowd가 smart link에 닿으면 경로 추종이 그 link를 맡고(처리기가 한 번 불리고 지금
// custom link가 그 link) crowd는 기다린다. FinishUsingCustomLink가 crowd에 끝을 알리면(UE
// OnAgentFinishedCustomLink) link를 지나 목표에 닿는다.
TEST(CrowdFollowing_CustomLinkStartAndFinish) {
    FinishRecord record;
    // link 처리기가 참조로 잡는다 — World(fixture)보다 오래 산다.
    uint32 reached = 0;
    ObjectHandle reachedBy;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    SpawnFloor(world, Vec3d(-CustomLinkFloorCenterX, 0.0, 0.0),
               Vec3d(CustomLinkFloorHalf, LongHalfWidth, SlabHalfZ));
    SpawnFloor(world, Vec3d(CustomLinkFloorCenterX, 0.0, 0.0),
               Vec3d(CustomLinkFloorHalf, LongHalfWidth, SlabHalfZ));
    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    ObjectHandle simple;
    ObjectHandle smart;
    REQUIRE(world.With<NavLinkProxy>(proxy.Value(), [&](NavLinkProxy& value) noexcept {
        simple = value.LinkComponentHandle();
        smart = value.SmartLinkComponentHandle();
    }));
    REQUIRE(world.With<NavLinkComponent>(
        simple, [](NavLinkComponent& value) noexcept { return value.SetLinks({}).IsOk(); }));
    REQUIRE(world.With<NavLinkCustomComponent>(smart, [&](NavLinkCustomComponent& link) noexcept {
        link.SetLinkData(Vec3d(-LinkPointX, LineY, LinkPointZ),
                         Vec3d(LinkPointX, LineY, LinkPointZ), NavLinkDirection::BothWays);
        link.SetNavigationRelevancy(true);
        link.SetMoveReachedLink(NavMoveReachedLinkDelegate::CreateLambda(
            [&](NavLinkCustomComponent&, ObjectHandle pathFollowing, const Vec3d&) noexcept {
                ++reached;
                reachedBy = pathFollowing;
            }));
    }));
    NavigationWorldSubsystem* const navigation = BuildNavmesh(world, VolumeScale);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);

    const Vec3d start(-CustomLinkWalkX, LineY, 0.0);
    const Vec3d goal(CustomLinkWalkX, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(!path.partial);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());

    // link에 닿으면 처리기가 한 번 불리고 crowd 경로 추종이 그 link를 맡는다.
    for (int frame = 0; frame < MaxMoveFrames && reached == 0u; ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(reached == 1u);
    CHECK(reachedBy == walker.crowd);
    auto current = WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        return value.CurrentCustomLink();
    });
    REQUIRE(current);
    CHECK(current.Value() == smart);
    // 맡은 동안 crowd는 기다린다 — 움직이지 않고 끝나지 않는다.
    const Vec3d waiting = FeetOf(world, walker);
    fixture.Frames(CustomLinkWaitFrames);
    CHECK(Distance2D(FeetOf(world, walker), waiting) < CustomLinkStillTolerance);
    CHECK(StatusOf(world, walker) == PathFollowingStatus::Moving);
    CHECK(record.count == 0);
    CHECK(reached == 1u);

    // 끝을 알리면 link를 지나 목표에 닿는다.
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.FinishUsingCustomLink(smart);
    }));
    CHECK(RunUntilIdle(fixture, world, walker) < MaxMoveFrames);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
}

// 42.5.5절·차이 18: crowd가 받지 않는 경로(다른 nav agent, 옛 navmesh 빌드)는 Warning 뒤
// InvalidPath다(다시 찾기 대기가 아니다).
TEST(CrowdFollowing_RejectsForeignPaths) {
    CrowdWarningCounter agentCounter("the crowd uses nav agent");
    CrowdWarningCounter buildCounter("was not accepted by the navigation crowd");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(agentCounter) && logs.AddSink(buildCounter));
    LogInstallScope installed(logs);
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath foreign = FindCrowdPath(world, *navigation, walker, start, goal);
    foreign.agentIndex = 1;
    (void)Request(world, walker, goal, Move(foreign));
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::InvalidPath));
    NavPath stale = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(navigation->Rebuild());
    fixture.Frames(SettleFrames);
    (void)Request(world, walker, goal, Move(stale));
    REQUIRE(record.count == 2);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::InvalidPath));
    (void)logs.Pump();
    CHECK(agentCounter.warnings == 1);
    CHECK(buildCounter.warnings == 1);
}

// 42.5.1절·차이 21: AI가 빙의한 Pawn의 crowd 컴포넌트를 Initialize하면 이동을 넘겨받고(Warning)
// 컨트롤러 경로 추종의 연결이 끊긴다.
TEST(CrowdFollowing_PossessedPawnTakesOverMovement) {
    CrowdWarningCounter counter("takes over nav movement");
    CrowdLogs logs(counter);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    const Walker walker = SpawnWalker(world, Vec3d(), false);
    REQUIRE(!walker.crowd.IsNull());
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(walker.pawn); }));
    auto controllerFollowing = world.With<AiController>(
        ai.Value(), [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    REQUIRE(controllerFollowing && !controllerFollowing.Value().IsNull());
    Initialize(world, walker);
    CHECK(world
              .With<NavMovementComponent>(walker.movement,
                                          [&](NavMovementComponent& value) noexcept {
                                              return value.PathFollowingAgent() == walker.crowd;
                                          })
              .Value());
    CHECK(world
              .With<PathFollowingComponent>(controllerFollowing.Value(),
                                            [](PathFollowingComponent& value) noexcept {
                                                return value.NavMovement().IsNull();
                                            })
              .Value());
    logs.Pump();
    CHECK(counter.warnings == 1);
}

// 42.20절 H-1: 이동 중 crowd가 다시 만들어지며 거부하면(반경 상한 초과) 이동은 Warning 뒤
// Aborted·InvalidPath로 끝난다(점 둘 경로를 직선으로 걷지 않는다).
TEST(CrowdFollowing_RejectedMidMoveAborts) {
    CrowdWarningCounter counter("was rejected by the navigation crowd");
    CrowdLogs logs(counter);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-600.0, LineY, 0.0);
    const Vec3d goal(600.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    fixture.Frames(SettleFrames);
    ResizeCapsule(world, walker, OversizedRadius);
    REQUIRE(navigation->Rebuild());
    fixture.Frames(SettleFrames);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::InvalidPath));
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.IsCrowdRegistered());
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Disabled);
    }));
    logs.Pump();
    CHECK(counter.warnings == 1);
}

// 42.5.5절·42.16절 M-3: 다시 찾기 질의가 있으면 이동 중 navmesh 다시 짓기(crowd 다시 만들기) 뒤
// 새 경로로 조각을 다시 걸어 끝에 닿는다.
TEST(CrowdFollowing_RepathAfterRebuildReachesGoal) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-600.0, LineY, 0.0);
    const Vec3d goal(600.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPathQuery query;
    query.start = start;
    query.end = goal;
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.OnPathfindingQuery(query);
    }));
    NavPathResult found = navigation->FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    REQUIRE(Request(world, walker, goal, Move(found.path), &query).IsValid());
    fixture.Frames(SettleFrames);
    REQUIRE(navigation->Rebuild());
    NavCrowd* const crowd = navigation->Crowd();
    REQUIRE(crowd != nullptr);
    CHECK(crowd->IsRebuildPending());
    RunUntilIdle(fixture, world, walker);
    CHECK(!crowd->IsRebuildPending());
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
}

// 42.5.5절: crowd 속도가 0이라 멈춰 있으면(최대 속력 0) 막힘 감지가 Blocked로 끝낸다.
TEST(CrowdFollowing_BlockedWhenNotMoving) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    CHECK(world.With<CrowdRecordingMovement>(
        walker.movement,
        [](CrowdRecordingMovement& value) noexcept { CHECK(value.SetMaxSpeed(0.0)); }));
    Initialize(world, walker);
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.SetBlockDetection(PathFollowingComponent::DefaultBlockDetectionDistance,
                                      FastBlockInterval, BlockSamples));
    }));
    Record(world, walker, record);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    RunUntilIdle(fixture, world, walker, BlockedFrames);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Blocked);
    CHECK(Distance2D(FeetOf(world, walker), start) < 1.0);
}

// 42.20절 L-4: Initialize 없이 받은 이동은 crowd 밖(부모 경로 추종)이고 Warning은 한 번이다.
TEST(CrowdFollowing_MoveBeforeInitializeWarnsOnce) {
    CrowdWarningCounter counter("moves before Initialize");
    CrowdLogs logs(counter);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloorNavmesh(world) != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Record(world, walker, record);
    REQUIRE(
        Request(world, walker, goal, MakeDirectPath(fixture.allocator, {start, goal})).IsValid());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(!value.IsCrowdRegistered());
    }));
    RunUntilIdle(fixture, world, walker);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    REQUIRE(
        Request(world, walker, start, MakeDirectPath(fixture.allocator, {goal, start})).IsValid());
    logs.Pump();
    CHECK(counter.warnings == 1);
}

// 42.5.4절: 떨어지는 중에는 crowd 속도를 넣지 않고(UE), affectFallingVelocity면 넣는다. 떨어지는 중
// move focus는 이동 대상 전방이다.
TEST(CrowdFollowing_FallingVelocity) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goal);
    REQUIRE(Request(world, walker, goal, Move(path)).IsValid());
    CHECK(world.With<CrowdRecordingMovement>(
        walker.movement, [](CrowdRecordingMovement& value) noexcept { value.falling = true; }));
    const int32 before = MovementOf(world, walker).directMoves;
    const Vec3d velocity(InputVelocity, 0.0, 0.0);
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.ApplyCrowdVelocity(velocity, goal, false, false);
    }));
    CHECK(MovementOf(world, walker).directMoves == before);
    auto location =
        world.With<Actor>(walker.pawn, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    REQUIRE(location);
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        const Optional<Vec3d> focus = value.MoveFocus(false);
        REQUIRE(focus.HasValue());
        // 회전 없는 Pawn의 전방은 +x다.
        CHECK((focus.Value() -
               (location.Value() + Vec3d(PathFollowingComponent::MoveFocusDistance, 0.0, 0.0)))
                  .IsNearlyZero(1.0e-6));
        value.SetCrowdAffectFallingVelocity(true);
        value.ApplyCrowdVelocity(velocity, goal, false, false);
    }));
    CHECK(MovementOf(world, walker).directMoves == before + 1);
}

// 42.5.4절(UE ShouldTrackMovingGoal): navmesh 경로 마지막 조각의 목표 Actor 위치를 crowd에 알리고,
// 목표가 움직이면 그 위치도 옮는다. 알린 위치는 지금 목적지가 된다.
TEST(CrowdFollowing_TracksMovingGoalActor) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goalFeet(300.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    const Walker target = SpawnWalker(world, goalFeet, false);
    REQUIRE(!walker.crowd.IsNull() && !target.pawn.IsNull());
    Initialize(world, walker);
    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, start, goalFeet);
    auto id = WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        return value.RequestMove(AiMoveRequest::ToActor(target.pawn), Move(path));
    });
    REQUIRE(id && id.Value().IsValid());
    Vec3d first;
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        CHECK(value.IsFinalPathPart());
        CHECK(value.CrowdTrackMovingGoal(first));
    }));
    auto root =
        world.With<Actor>(target.pawn, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    CHECK(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        return scene
            .SetWorldLocationAndRotation(scene.WorldLocation() + Vec3d(0.0, GoalShift, 0.0),
                                         Quatd::Identity())
            .IsOk();
    }));
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        Vec3d moved;
        CHECK(value.CrowdTrackMovingGoal(moved));
        CHECK((moved - first - Vec3d(0.0, GoalShift, 0.0)).IsNearlyZero(1.0e-6));
        value.OnCrowdMovingGoalUpdated(moved);
        REQUIRE(value.CurrentTargetLocation().HasValue());
        CHECK((value.CurrentTargetLocation().Value() - moved).IsNearlyZero(1.0e-9));
    }));
    // 직선 경로(직접 속도)는 crowd 목표 따라가기를 쓰지 않는다.
    REQUIRE(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
                return value
                    .RequestMove(AiMoveRequest::ToActor(target.pawn),
                                 MakeDirectPath(fixture.allocator, {start, goalFeet}))
                    .IsValid();
            }).Value());
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        Vec3d ignored;
        CHECK(!value.CrowdTrackMovingGoal(ignored));
    }));
}

// 42.20절: 멈춘 동안 navmesh를 다시 지어도(crowd 다시 만들기·다시 찾기) 멈춘 채 남고, 재개하면 새
// 경로로 끝에 닿는다.
TEST(CrowdFollowing_PausedMoveSurvivesRebuild) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-600.0, LineY, 0.0);
    const Vec3d goal(600.0, LineY, 0.0);
    const Walker walker = SpawnWalker(world, start);
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    Record(world, walker, record);
    fixture.Frames(1);
    NavPathQuery query;
    query.start = start;
    query.end = goal;
    CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
        value.OnPathfindingQuery(query);
    }));
    NavPathResult found = navigation->FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    REQUIRE(Request(world, walker, goal, Move(found.path), &query).IsValid());
    fixture.Frames(PauseFrames);
    CHECK(WithCrowd(world, walker,
                    [](CrowdFollowingComponent& value) noexcept { value.PauseMove(); }));
    fixture.Frames(SettleFrames);
    const Vec3d paused = FeetOf(world, walker);
    REQUIRE(navigation->Rebuild());
    fixture.Frames(PauseFrames);
    CHECK(record.count == 0);
    CHECK(StatusOf(world, walker) == PathFollowingStatus::Paused);
    CHECK(Distance2D(FeetOf(world, walker), paused) < 1.0);
    CHECK(WithCrowd(world, walker,
                    [](CrowdFollowingComponent& value) noexcept { value.ResumeMove(); }));
    RunUntilIdle(fixture, world, walker);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
}

// 42.16절 M-1: 가운데 Obstacle volume을 빼는 filter로 찾은 경로를 filter와 함께 넘기면 crowd가 그
// 영역을 지나지 않고 끝에 닿는다. crowd 가시 최적화는 기본으로 통로 시작 poly의 area 안에서만
// 질러가므로(UE bSingleAreaVisibilityOptimization) 그 옵션을 꺼야 agent filter가 질러가기를
// 가른다(42.21절). 대조로 filter 없이 넘긴 agent는 기본 filter(Obstacle 통과)로 영역을 질러간다.
TEST(CrowdFollowing_FilteredPathAvoidsExcludedArea) {
    FinishRecord controlRecord;
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    SpawnFloor(world, Vec3d(), Vec3d(FloorHalf, FloorHalf, SlabHalfZ));
    NamePool* const names = world.Objects().Names();
    REQUIRE(names != nullptr);
    auto obstacle = names->TryIntern(NavAreaObstacleName);
    REQUIRE(obstacle);
    auto volume = world.SpawnActor<NavModifierVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), ExcludedVolumeScale)));
    REQUIRE(volume);
    CHECK(world.With<NavModifierVolume>(volume.Value(), [&](NavModifierVolume& value) noexcept {
        value.SetArea(obstacle.Value());
    }));
    NavigationWorldSubsystem* const navigation = BuildNavmesh(world, VolumeScale);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    NavCrowd* const crowd = navigation->Crowd();
    REQUIRE(crowd != nullptr);
    crowd->SetSingleAreaVisibilityOptimization(false);
    NavQueryFilter filter(fixture.allocator);
    NavFilterArea excluded;
    excluded.area = obstacle.Value();
    excluded.excluded = true;
    REQUIRE(filter.areas.TryPushBack(excluded));
    // start에서 goal로 걷는 동안 발이 영역 안쪽(둘레 여유를 뺀)에 들어갔는지를 entered에 둔다.
    auto walkAcross = [&](const Vec3d& start, const Vec3d& goal, const NavQueryFilter* used,
                          FinishRecord& finish, bool& entered) noexcept {
        const Walker walker = SpawnWalker(world, start);
        REQUIRE(!walker.crowd.IsNull());
        Initialize(world, walker);
        Record(world, walker, finish);
        fixture.Frames(1);
        NavPathQuery query;
        query.start = start;
        query.end = goal;
        query.filter = used;
        CHECK(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
            value.OnPathfindingQuery(query);
        }));
        NavPathResult found = navigation->FindPath(query);
        REQUIRE(found.result == NavQueryResult::Success);
        AiMoveRequest request = AiMoveRequest::ToLocation(goal);
        request.filter = used;
        REQUIRE(WithCrowd(world, walker, [&](CrowdFollowingComponent& value) noexcept {
                    return value.RequestMove(request, Move(found.path)).IsValid();
                }).Value());
        entered = false;
        for (int frame = 0; frame < MaxMoveFrames && finish.count == 0; ++frame) {
            fixture.Frames(1);
            const Vec3d feet = FeetOf(world, walker);
            entered = entered || (math::Abs(feet.x) < ExcludedHalfX - ExcludedMargin &&
                                  math::Abs(feet.y) < ExcludedHalfY - ExcludedMargin);
        }

        REQUIRE(finish.count == 1);
        CHECK(finish.last.code == PathFollowingResultCode::Success);
        CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
    };
    // 대조는 영역 반대쪽 줄을 걸어 먼저 끝난 agent가 뒤 agent의 길에 남지 않는다(도착점끼리 약
    // 275 cm, 영역과도 멀어 남은 대조가 판정에 영향을 주지 않는다 — 리뷰 L-1).
    bool controlEntered = false;
    walkAcross(Vec3d(-600.0, -LineY, 0.0), Vec3d(600.0, -LineY, 0.0), nullptr, controlRecord,
               controlEntered);
    CHECK(controlEntered);
    bool entered = true;
    walkAcross(Vec3d(-600.0, LineY, 0.0), Vec3d(600.0, LineY, 0.0), &filter, record, entered);
    CHECK(!entered);
}

// 42.23절: crowd AI 컨트롤러의 경로 추종은 생성 형이 CrowdFollowingComponent다. 빙의하면 crowd에
// 등록하고 MoveToLocation이 crowd 조향(직접 이동 속도)으로 목표에 닿는다. 빙의를 풀면 빠지고 다시
// 빙의하면 다시 등록한다. 경로 추종이 하나라 넘겨받기 Warning이 없다.
TEST(CrowdAiController_PossessMovesThroughCrowd) {
    CrowdWarningCounter counter("takes over nav movement");
    CrowdLogs logs(counter);
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildFloorNavmesh(world) != nullptr);
    fixture.Frames(SettleFrames);
    const Vec3d start(-300.0, LineY, 0.0);
    const Vec3d goal(300.0, LineY, 0.0);
    auto pawn = world.SpawnActor<CrowdCapsulePawn>(SpawnParams::At(
        Transform(Quatd::Identity(), start + Vec3d(0.0, 0.0, static_cast<double>(AgentHalfHeight)),
                  Vec3d::One())));
    REQUIRE(pawn);
    auto ai = world.SpawnActor<CrowdAiController>();
    REQUIRE(ai);
    Walker walker;
    walker.pawn = pawn.Value();
    auto movement = world.With<Pawn>(
        walker.pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    REQUIRE(movement);
    walker.movement = movement.Value();
    auto following = world.With<AiController>(
        ai.Value(), [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    REQUIRE(following);
    walker.crowd = following.Value();
    // 생성 형이 crowd 경로 추종이다.
    REQUIRE(WithCrowd(world, walker, [](CrowdFollowingComponent&) noexcept {}));

    const uint32 baseline = CrowdAgentCount(world);
    auto possess = [&]() noexcept {
        auto possessed = world.With<Controller>(
            ai.Value(), [&](Controller& value) noexcept { return value.Possess(walker.pawn); });
        return possessed.IsOk();
    };
    REQUIRE(possess());
    CHECK(CrowdAgentCount(world) == baseline + 1);
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
              return value.IsCrowdSimulationEnabled();
          }).Value());

    auto moved = world.With<AiController>(
        ai.Value(), [&](AiController& value) noexcept { return value.MoveToLocation(goal); });
    REQUIRE(moved);
    REQUIRE(moved.Value().code == PathFollowingRequestResultCode::RequestSuccessful);
    // crowd 이동 방향은 crowd 갱신 hook만 정한다(부모 경로 추종 이동이면 0으로 남는다).
    fixture.Frames(SettleFrames);
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
              return value.CrowdAgentMoveDirection().x > 0.0;
          }).Value());
    CHECK(RunUntilIdle(fixture, world, walker) < MaxMoveFrames);
    CHECK(Distance2D(FeetOf(world, walker), goal) < ArriveTolerance);
    CHECK(MovementOf(world, walker).directMoves > 0);

    // 빙의를 풀면 crowd에서 빠지고 다시 빙의하면 다시 등록한다.
    REQUIRE(
        world.With<Controller>(ai.Value(), [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(CrowdAgentCount(world) == baseline);
    REQUIRE(possess());
    CHECK(CrowdAgentCount(world) == baseline + 1);
    logs.Pump();
    CHECK(counter.warnings == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 35.17절: 편집과 undo는 다음 편집 효과에서 crowd 등록을 옮기고, 움직이는 동안에는 막힌다.
TEST(CrowdFollowing_EditedStateMovesTheRegistration) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = BuildFloorNavmesh(world);
    REQUIRE(navigation != nullptr);
    fixture.Frames(SettleFrames);
    const Walker walker = SpawnWalker(world, Vec3d(-300.0, LineY, 0.0));
    REQUIRE(!walker.crowd.IsNull());
    Initialize(world, walker);
    component_edit_test_support::ComponentEditTarget target{
        &world, &world.Objects().Types(), &fixture.allocator, walker.crowd,
        GeneratedType<CrowdFollowingComponent>::Id()};
    const auto registered = [&]() noexcept {
        return WithCrowd(world, walker,
                         [](CrowdFollowingComponent& value) noexcept {
                             return value.IsCrowdRegistered();
                         })
            .Value();
    };
    CHECK(registered());
    component_edit_test_support::EditRecorder recorder(target);
    REQUIRE(target.EditEnum("simulationState", CrowdSimulationState::Disabled));
    CHECK(registered());
    world.FlushDeferredEditEffects();
    CHECK(!registered());
    REQUIRE(recorder.ready && recorder.Undo());
    world.FlushDeferredEditEffects();
    CHECK(registered());

    REQUIRE(target.Edit("separationWeight", -4.0f));
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.CrowdSeparationWeight() == 0.0f);
    }));

    fixture.Frames(1);
    NavPath path = FindCrowdPath(world, *navigation, walker, Vec3d(-300.0, LineY, 0.0),
                                 Vec3d(300.0, LineY, 0.0));
    REQUIRE(Request(world, walker, Vec3d(300.0, LineY, 0.0), Move(path)).IsValid());
    CHECK(!target.CanEdit("simulationState"));
    CHECK(target.CanEdit("separation"));

    // 움직이는 동안의 undo는 이동이 끝날 때 등록을 옮긴다.
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        value.AbortMove({}, PathFollowingResultFlags::None);
        CHECK(value.SetCrowdSimulationState(CrowdSimulationState::Disabled));
    }));
    REQUIRE(target.EditEnum("simulationState", CrowdSimulationState::Enabled));
    world.FlushDeferredEditEffects();
    REQUIRE(registered());
    fixture.Frames(1);
    path = FindCrowdPath(world, *navigation, walker, Vec3d(-300.0, LineY, 0.0),
                         Vec3d(300.0, LineY, 0.0));
    REQUIRE(Request(world, walker, Vec3d(300.0, LineY, 0.0), Move(path)).IsValid());
    REQUIRE(recorder.ready && recorder.Undo());
    world.FlushDeferredEditEffects();
    CHECK(WithCrowd(world, walker, [](CrowdFollowingComponent& value) noexcept {
        CHECK(value.CrowdSimulation() == CrowdSimulationState::Disabled);
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Enabled);
        CHECK(value.CrowdParams().simulation == NavCrowdSimulation::Enabled);
        CHECK(value.IsCrowdRegistered());
        // 다음 이동은 crowd 밖에서 걷는다. 그 경로는 점 최적화를 한다.
        NavPathQuery next;
        value.OnPathfindingQuery(next);
        CHECK(!next.skipStringPulling);
        value.AbortMove({}, PathFollowingResultFlags::None);
        CHECK(value.EffectiveSimulationState() == CrowdSimulationState::Disabled);
        CHECK(!value.IsCrowdRegistered());
    }));
}
#endif

} // namespace gameplay_crowd_following_tests_file
