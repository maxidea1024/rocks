#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMessage.h>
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
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Navigation/INavLinkCustom.generated.h>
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

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 경로 추종 시험이다(Docs/Design/EngineRuntime 39.4·39.7절, CR39c). 물리가 없는 World라 Floating
// 이동은 sweep 없이 받은 속도로 움직인다. 대부분은 손으로 만든 직선 경로(통로 빈)를 쓰고, 경로 위
// 판정(통로)은 평평한 바닥 navmesh에서 본다.
using namespace rocks;
namespace gameplay_path_following_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
// 시험 Pawn capsule(반경·반 높이 — 사람 크기)이다. 발은 Actor 위치 − 반 높이다.
constexpr float AgentRadius = 34.0f;
constexpr float AgentHalfHeight = 88.0f;
// 기본 도착 반경 = 34 × 0.1, 정밀 도착 agent 몫 = 34 × 1.1이다.
constexpr double DefaultRadius = 3.4;
constexpr double AgentReach = 34.0 * 1.1;
// 이동이 끝나기를 기다리는 프레임 상한이다(최대 속력 1200 cm/s — 1000 cm는 50 프레임).
constexpr int MaxMoveFrames = 240;
constexpr double FixedBraking = 200.0;
// 막힘 감지 시험 간격·표본 수다(4 프레임마다 표본 — 10개는 40 프레임 남짓).
constexpr double FastBlockInterval = 0.05;
constexpr uint32 BlockSamples = 10;
constexpr int BeforeBlockedFrames = 20;
constexpr int BlockedFrames = 80;
// navmesh 바닥(윗면 z = 0)과 경계 volume, 시험 줄(y — tile 다각형 변을 피한다)이다.
constexpr double FloorHalf = 1000.0;
constexpr double SlabHalfZ = 10.0;
const Vec3d VolumeScale(12.0, 12.0, 3.0);
constexpr double NavLineY = -137.3;
constexpr double OffNavmeshHeight = 5000.0;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

double Distance2D(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
}

// 받은 경로 추종 속도·입력을 기록하는 Floating 이동이다.
class RecordingMovement final : public FloatingPawnMovement {
    ROCKS_NATIVE_TYPE(RecordingMovement, FloatingPawnMovement, 0x4b1d7e93a0c25f68ull,
                      0x93e0a6c1d87b2f45ull)

public:
    explicit RecordingMovement(Allocator& allocator) noexcept : FloatingPawnMovement(allocator) {
    }

    void RequestDirectMove(const Vec3d& moveVelocity, bool forceMaxSpeed) noexcept override {
        ++directMoves;
        if (forceMaxSpeed) {
            ++forcedMoves;
        } else {
            ++unforcedMoves;
        }

        FloatingPawnMovement::RequestDirectMove(moveVelocity, forceMaxSpeed);
    }

    void RequestPathMove(const Vec3d& moveInput) noexcept override {
        ++pathMoves;
        lastInput = moveInput;
        FloatingPawnMovement::RequestPathMove(moveInput);
    }

    // 거짓이면 떨어지는 캐릭터처럼 경로 추종이 멈출 수 없다(UE CanStopPathFollowing).
    bool CanStopPathFollowing() const noexcept override {
        return canStop;
    }

    bool canStop = true;
    int32 directMoves = 0;
    int32 forcedMoves = 0;
    int32 unforcedMoves = 0;
    int32 pathMoves = 0;
    Vec3d lastInput;
};

// 받은 AI 메시지를 시험이 처리하는 brain이다(Tick 없음 — Process가 관찰자에 보낸다).
class MessageBrain final : public BrainComponent {
    ROCKS_NATIVE_TYPE(MessageBrain, BrainComponent, 0x5e83c1a7d29f4b60ull, 0xb4170e6c93a8d25full)

public:
    explicit MessageBrain(Allocator& allocator) noexcept : BrainComponent(allocator) {
    }

    bool Process() noexcept {
        return ProcessMessages();
    }
};

// 사용자 도착 조건으로 link 시작 도착을 늦추는 smart link다(open이 참일 때만 닿는다).
class ReachGateLink final : public NavLinkCustomComponent {
    ROCKS_NATIVE_TYPE(ReachGateLink, NavLinkCustomComponent, 0x7265616368676174ull,
                      0x1d6b93f2a40c58e7ull)

public:
    explicit ReachGateLink(Allocator& allocator) noexcept : NavLinkCustomComponent(allocator) {
    }

    bool IsLinkUsingCustomReachCondition(ObjectHandle) const noexcept override {
        return true;
    }

    bool HasReachedLinkStart(ObjectHandle, const Vec3d&, const NavPathPoint& linkStart,
                             const NavPathPoint& linkEnd) const noexcept override {
        ++asks;
        lastStart = linkStart.location;
        lastEnd = linkEnd.location;
        return open;
    }

    bool open = false;
    mutable uint32 asks = 0;
    mutable Vec3d lastStart;
    mutable Vec3d lastEnd;
};

// capsule 뿌리와 기록 이동을 가진 Pawn이다.
class CapsulePawn final : public Pawn {
    ROCKS_NATIVE_TYPE(CapsulePawn, Pawn, 0xd5a20e7c19f34b86ull, 0x2c7f91b0e4a6d358ull)

public:
    explicit CapsulePawn(Allocator& allocator) noexcept : Pawn(allocator) {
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

        auto movement = GetWorld().AddComponent<RecordingMovement>(Handle());
        return movement ? Result<void>::Success() : Result<void>::Failure(movement.Error());
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<RecordingMovement>(types);
    if (registered) {
        registered = RegisterOne<CapsulePawn>(types);
    }

    if (registered) {
        registered = RegisterOne<MessageBrain>(types);
    }

    if (registered) {
        registered = RegisterOne<ReachGateLink>(types);
    }

    return registered;
}

struct Fixture {
    explicit Fixture(bool withNavigation = false) noexcept {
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

// AI·Pawn·이동·경로 추종 한 벌이다.
struct Agent {
    ObjectHandle ai;
    ObjectHandle pawn;
    ObjectHandle movement;
    ObjectHandle pathFollowing;
};

ObjectHandle SpawnCapsulePawn(World& world, const Vec3d& feet) noexcept {
    const Vec3d at = feet + Vec3d(0.0, 0.0, static_cast<double>(AgentHalfHeight));
    auto spawned = world.SpawnActor<CapsulePawn>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    return spawned ? spawned.Value() : ObjectHandle{};
}

// feet에 선 Pawn을 AI가 Possess한 한 벌이다. 실패하면 handle이 비었다.
Agent SpawnAgent(World& world, const Vec3d& feet) noexcept {
    Agent agent;
    auto ai = world.SpawnActor<AiController>();
    if (!ai) {
        return agent;
    }

    agent.ai = ai.Value();
    agent.pawn = SpawnCapsulePawn(world, feet);
    if (agent.pawn.IsNull()) {
        return agent;
    }

    auto possessed = world.With<Controller>(
        agent.ai, [&](Controller& value) noexcept { return value.Possess(agent.pawn); });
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

NavPath MakePath(Allocator& allocator, std::initializer_list<Vec3d> points,
                 bool partial = false) noexcept {
    NavPath path(allocator);
    for (const Vec3d& point : points) {
        NavPathPoint value;
        value.location = point;
        CHECK(path.points.TryPushBack(value));
    }

    path.partial = partial;
    return path;
}

// 끝난 요청 기록이다(requestFinished 구독).
struct FinishRecord {
    int32 count = 0;
    AiRequestId lastId;
    PathFollowingResult last;
    AiRequestId previousId;
    PathFollowingResult previous;
};

void Record(World& world, const Agent& agent, FinishRecord& record) noexcept {
    FinishRecord* const target = &record;
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [target](PathFollowingComponent& value) noexcept {
            CHECK(value.requestFinished
                      .TryAddLambda(
                          [target](AiRequestId id, const PathFollowingResult& result) noexcept {
                              target->previousId = target->lastId;
                              target->previous = target->last;
                              target->lastId = id;
                              target->last = result;
                              ++target->count;
                          })
                      .IsOk());
        }));
}

AiRequestId Request(World& world, const Agent& agent, const AiMoveRequest& request,
                    NavPath&& path) noexcept {
    auto id = world.With<PathFollowingComponent>(agent.pathFollowing,
                                                 [&](PathFollowingComponent& value) noexcept {
                                                     return value.RequestMove(request, Move(path));
                                                 });
    return id ? id.Value() : AiRequestId::Invalid();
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

Vec3d VelocityOf(World& world, const Agent& agent) noexcept {
    auto velocity = world.With<NavMovementComponent>(
        agent.movement, [](NavMovementComponent& value) noexcept { return value.Velocity(); });
    return velocity ? velocity.Value() : Vec3d();
}

void TeleportFeet(World& world, const Agent& agent, const Vec3d& feet) noexcept {
    auto root =
        world.With<Actor>(agent.pawn, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    CHECK(world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(
            feet + Vec3d(0.0, 0.0, static_cast<double>(AgentHalfHeight)), Quatd::Identity());
    }));
}

// Idle이 될 때까지 프레임을 돌린다. 돌린 프레임 수(상한이면 상한)다.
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

Optional<Vec3d> MoveFocusSlot(World& world, const Agent& agent) noexcept {
    auto focus = world.With<AiController>(agent.ai, [](AiController& value) noexcept {
        return value.FocalPointForPriority(AiFocusPriority::Move);
    });
    return focus ? focus.Value() : Optional<Vec3d>();
}

} // namespace

// 39.4절: 점이 둘 미만·음수·비유한 반경·이동 연결 없음은 Invalid이고 id를 쓰지 않는다. Idle에서는
// Tick이 꺼져 있고 요청을 받으면 켜진다.
TEST(PathFollowing_RejectsInvalidRequests) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    // Pawn 없는 AI는 이동 연결이 없다(Warning).
    auto lonely = world.SpawnActor<AiController>();
    REQUIRE(lonely);
    Agent unbound;
    unbound.ai = lonely.Value();
    unbound.pathFollowing = world
                                .With<AiController>(lonely.Value(),
                                                    [](AiController& value) noexcept {
                                                        return value.PathFollowingHandle();
                                                    })
                                .Value();
    CHECK(Request(world, unbound, AiMoveRequest::ToLocation(Vec3d(100.0, 0.0, 0.0)),
                  MakePath(fixture.allocator, {Vec3d(), Vec3d(100.0, 0.0, 0.0)})) ==
          AiRequestId::Invalid());

    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull() && !agent.movement.IsNull());
    CHECK(Request(world, agent, AiMoveRequest::ToLocation(Vec3d()),
                  MakePath(fixture.allocator, {Vec3d()})) == AiRequestId::Invalid());
    AiMoveRequest negative = AiMoveRequest::ToLocation(Vec3d(100.0, 0.0, 0.0));
    negative.acceptanceRadius = -5.0;
    CHECK(Request(world, agent, negative,
                  MakePath(fixture.allocator, {Vec3d(), Vec3d(100.0, 0.0, 0.0)})) ==
          AiRequestId::Invalid());
    AiMoveRequest notFinite = negative;
    notFinite.acceptanceRadius = platform::PlatformMath::QuietNaN<double>();
    CHECK(Request(world, agent, notFinite,
                  MakePath(fixture.allocator, {Vec3d(), Vec3d(100.0, 0.0, 0.0)})) ==
          AiRequestId::Invalid());
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(value.Status() == PathFollowingStatus::Idle);
            CHECK(!value.IsTickEnabled());
            CHECK(!value.HasValidPath() && value.Path() == nullptr);
        }));

    const AiRequestId id = Request(world, agent, AiMoveRequest::ToLocation(Vec3d(100.0, 0.0, 0.0)),
                                   MakePath(fixture.allocator, {Vec3d(), Vec3d(100.0, 0.0, 0.0)}));
    CHECK(id == AiRequestId::FromValue(1));
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(value.Status() == PathFollowingStatus::Moving);
            CHECK(value.IsTickEnabled());
            CHECK(value.HasValidPath() && value.HasDirectPath() && !value.HasPartialPath());
            CHECK(Near(value.AcceptanceRadius(), DefaultRadius));
        }));
}

// 39.4절: 구간마다 끝에서 다음 구간으로 넘어가고(중간은 force 표지 참, 마지막 구간은 거짓) 마지막
// 구간 정밀 도착으로 성공한다. move focus는 목적지 + 방향 × 500이고 끝나면 비운다. 끝나면 속도 0·
// Tick 끔·DidMoveReachGoal.
TEST(PathFollowing_FollowsSegmentsToGoal) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const Vec3d corner(300.0, 0.0, 0.0);
    const Vec3d goal(300.0, 300.0, 0.0);
    const AiRequestId id = Request(world, agent, AiMoveRequest::ToLocation(goal),
                                   MakePath(fixture.allocator, {Vec3d(), corner, goal}));
    REQUIRE(id.IsValid());
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            CHECK(value.CurrentPathIndex() == 0 && value.NextPathIndex() == 1);
            CHECK(NearVector(value.CurrentTargetLocation().Value(), corner));
            CHECK(NearVector(value.CurrentDirection(), Vec3d(1.0, 0.0, 0.0)));
        }));
    CHECK(NearVector(MoveFocusSlot(world, agent).Value(), Vec3d(800.0, 0.0, 0.0)));
    CHECK(world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        CHECK(value.IsFollowingAPath());
        CHECK(NearVector(value.ImmediateMoveDestination().Value(), corner));
    }));

    bool sawSecondSegment = false;
    for (int frame = 0; frame < MaxMoveFrames && record.count == 0; ++frame) {
        fixture.Frames(1);
        auto next = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& value) noexcept { return value.NextPathIndex(); });
        if (!sawSecondSegment && record.count == 0 && next && next.Value() == 2) {
            sawSecondSegment = true;
            CHECK(NearVector(MoveFocusSlot(world, agent).Value(), Vec3d(300.0, 800.0, 0.0)));
        }
    }

    CHECK(sawSecondSegment);
    REQUIRE(record.count == 1);
    CHECK(record.lastId == id);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, agent), goal) <= DefaultRadius + AgentReach);
    CHECK(!MoveFocusSlot(world, agent).HasValue());
    CHECK(NearVector(VelocityOf(world, agent), Vec3d()));
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [](PathFollowingComponent& value) noexcept {
                                                 CHECK(value.DidMoveReachGoal());
                                                 CHECK(!value.IsTickEnabled());
                                                 CHECK(!value.CurrentTargetLocation().HasValue());
                                             }));
    CHECK(world.With<RecordingMovement>(agent.movement, [](RecordingMovement& value) noexcept {
        CHECK(value.forcedMoves > 0 && value.unforcedMoves > 0);
        CHECK(value.pathMoves == 0);
    }));
    CHECK(world.With<AiController>(agent.ai, [](AiController& value) noexcept {
        CHECK(!value.IsFollowingAPath());
        CHECK(!value.ImmediateMoveDestination().HasValue());
    }));
}

// 39.4절: 가속 추종은 입력 단위 벡터를 넣고, 감속 구간(끝에서 제동 거리를 넘는 구간 시작)부터 경로
// 끝까지 거리가 제동 거리보다 짧으면 입력을 거리 / 제동 거리로 줄인다.
TEST(PathFollowing_AccelerationInputDecelerates) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    CHECK(
        world.With<NavMovementComponent>(agent.movement, [](NavMovementComponent& value) noexcept {
            NavMovementProperties properties = value.GetNavMovementProperties();
            properties.useAccelerationForPaths = true;
            CHECK(value.SetNavMovementProperties(properties));
            value.SetFixedBrakingDistance(static_cast<float>(FixedBraking));
        }));
    const Vec3d end(1000.0, 0.0, 0.0);
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {Vec3d(), Vec3d(600.0, 0.0, 0.0), end}))
                .IsValid());
    // 끝에서 400 > 200이 처음 넘는 구간 시작은 1이다.
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [](PathFollowingComponent& value) noexcept {
                                                 CHECK(value.DecelerationSegmentIndex() == 1);
                                             }));

    int deceleratingFrames = 0;
    int fullFrames = 0;
    for (int frame = 0; frame < MaxMoveFrames && record.count == 0; ++frame) {
        const Vec3d before = FeetOf(world, agent);
        fixture.Frames(1);
        if (record.count != 0) {
            break;
        }

        CHECK(world.With<PathFollowingComponent>(
            agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
                const double length = value.CurrentMoveInput().Length();
                if (value.IsDecelerating()) {
                    ++deceleratingFrames;
                    CHECK(value.CurrentPathIndex() >= 1);
                    CHECK(Near(length, Distance(before, end) / FixedBraking, 1.0e-9));
                } else {
                    ++fullFrames;
                    CHECK(Near(length, 1.0, 1.0e-9));
                }
            }));
    }

    CHECK(deceleratingFrames > 0 && fullFrames > 0);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(world.With<RecordingMovement>(agent.movement, [](RecordingMovement& value) noexcept {
        CHECK(value.pathMoves > 0 && value.directMoves == 0);
    }));
}

// 39.4절: 정밀 도착 판정 시작 점(끝에서 최종 반경을 넘는 첫 점)과 부분 경로의 최종 반경(요청 반경 −
// 경로 끝에서 원래 목표까지). 부분 경로 성공은 DidMoveReachGoal이 아니다.
TEST(PathFollowing_PreciseCheckAndPartialRadius) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const auto preciseStart = [&]() noexcept {
        auto start = world.With<PathFollowingComponent>(
            agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
                return value.PreciseAcceptanceCheckStartIndex();
            });
        return start ? start.Value() : PathFollowingComponent::NoPathIndex;
    };
    const auto abort = [&]() noexcept {
        CHECK(world.With<PathFollowingComponent>(
            agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
                value.AbortMove({}, PathFollowingResultFlags::UserAbort);
            }));
    };

    AiMoveRequest request = AiMoveRequest::ToLocation(Vec3d(260.0, 0.0, 0.0));
    request.acceptanceRadius = 100.0;
    // 부분 경로 아님: 최종 반경 100 — 끝에서 200 > 100인 점 0.
    REQUIRE(Request(world, agent, request,
                    MakePath(fixture.allocator,
                             {Vec3d(), Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0)}))
                .IsValid());
    CHECK(preciseStart() == 0);
    abort();
    CHECK(preciseStart() == PathFollowingComponent::NoPathIndex);
    // 짧은 경로(50 < 100)는 점 0까지 와도 넘지 않는다 — 0.
    REQUIRE(Request(world, agent, request,
                    MakePath(fixture.allocator, {Vec3d(), Vec3d(50.0, 0.0, 0.0)}))
                .IsValid());
    CHECK(preciseStart() == 0);
    abort();

    // 부분 경로: 최종 반경 = max(100 − 60, 3.4) = 40 — 끝에서 100 > 40인 점 1.
    record = FinishRecord();
    REQUIRE(Request(world, agent, request,
                    MakePath(fixture.allocator,
                             {Vec3d(), Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0)}, true))
                .IsValid());
    CHECK(preciseStart() == 1);
    CHECK(world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { CHECK(value.HasPartialPath()); }));
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    // 최종 반경 40 + agent 몫 안에서 끝났다.
    CHECK(Distance2D(FeetOf(world, agent), Vec3d(200.0, 0.0, 0.0)) <= 40.0 + AgentReach);
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [](PathFollowingComponent& value) noexcept {
                                                 CHECK(!value.DidMoveReachGoal());
                                                 CHECK(!value.HasPartialPath());
                                             }));
}

// 39.4절: 움직이지 못하는 agent는 표본이 꽉 찰 때 Blocked로 끝난다. 막힘 감지를 끄면 끝나지 않는다.
TEST(PathFollowing_BlockedWhenStuck) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    CHECK(
        world.With<FloatingPawnMovement>(agent.movement, [](FloatingPawnMovement& value) noexcept {
            CHECK(value.SetMaxSpeed(0.0));
        }));
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(value.SetBlockDetection(PathFollowingComponent::DefaultBlockDetectionDistance,
                                          FastBlockInterval, BlockSamples));
        }));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(Vec3d(500.0, 0.0, 0.0)),
                    MakePath(fixture.allocator, {Vec3d(), Vec3d(500.0, 0.0, 0.0)}))
                .IsValid());
    fixture.Frames(BeforeBlockedFrames);
    CHECK(record.count == 0);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    fixture.Frames(BlockedFrames - BeforeBlockedFrames);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Blocked);

    // 막힘 감지를 끄면 같은 시간 동안 끝나지 않는다.
    CHECK(world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { value.SetMoveBlockDetection(false); }));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(Vec3d(500.0, 0.0, 0.0)),
                    MakePath(fixture.allocator, {Vec3d(), Vec3d(500.0, 0.0, 0.0)}))
                .IsValid());
    fixture.Frames(BlockedFrames);
    CHECK(record.count == 1);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
}

// 39.4절: 멈춤은 속도 0·Tick 끔, 다른 id·Idle은 무시한다. 제자리 재개는 같은 구간, 옮긴 뒤 재개는
// 구간을 다시 고르고 끝까지 간다.
TEST(PathFollowing_PauseAndResume) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const Vec3d end(1000.0, 0.0, 0.0);
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {Vec3d(), end}))
                .IsValid());
    fixture.Frames(5);
    const Vec3d moving = FeetOf(world, agent);
    CHECK(moving.x > 0.0);

    CHECK(world.With<AiController>(agent.ai,
                                   [](AiController& value) noexcept { CHECK(value.PauseMove()); }));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Paused);
    CHECK(NearVector(VelocityOf(world, agent), Vec3d()));
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { CHECK(!value.IsTickEnabled()); }));
    fixture.Frames(5);
    CHECK(NearVector(FeetOf(world, agent), moving));

    // 다른 id는 잇지 않는다.
    CHECK(world.With<AiController>(agent.ai, [](AiController& value) noexcept {
        CHECK(!value.ResumeMove(AiRequestId::FromValue(99)));
    }));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Paused);
    // 제자리 재개는 같은 구간이다.
    CHECK(world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { CHECK(value.ResumeMove()); }));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    fixture.Frames(2);
    CHECK(FeetOf(world, agent).x > moving.x);

    // 옮긴 뒤(반경 34 넘게) 재개는 구간을 다시 고르고 끝까지 간다.
    CHECK(world.With<AiController>(agent.ai,
                                   [](AiController& value) noexcept { CHECK(value.PauseMove()); }));
    TeleportFeet(world, agent, Vec3d(600.0, 0.0, 0.0));
    CHECK(world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { CHECK(value.ResumeMove()); }));
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(value.Status() == PathFollowingStatus::Moving);
            CHECK(value.CurrentPathIndex() == 0);
        }));
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);

    // Idle의 멈춤·재개는 아무것도 하지 않는다(요청 없는 Paused·끝 알림이 없다).
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [](PathFollowingComponent& value) noexcept {
                                                 value.PauseMove();
                                                 CHECK(value.Status() == PathFollowingStatus::Idle);
                                                 value.ResumeMove();
                                             }));
    CHECK(record.count == 1);
}

// AiRuntime 7.6절: 자원 잠금이 이동을 멈추고, 모두 풀거나 강제로 풀면 잇는다. 이미 잠겼으면 다시
// 멈추지 않고, 한 우선순위만 풀면 그대로 멈춘다. 잠기지 않았을 때 강제 풀기는 아무것도 하지 않는다.
TEST(PathFollowing_ResourceLock) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    const Vec3d end(1000.0, 0.0, 0.0);
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {Vec3d(), end}))
                .IsValid());
    fixture.Frames(2);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(!value.IsResourceLocked());
            value.LockResource(AiRequestPriority::Logic);
            CHECK(value.IsResourceLocked());
            CHECK(value.Status() == PathFollowingStatus::Paused);
            value.LockResource(AiRequestPriority::HardScript);
            value.ClearResourceLock(AiRequestPriority::Logic);
            CHECK(value.IsResourceLocked());
            CHECK(value.Status() == PathFollowingStatus::Paused);
            value.ClearResourceLock(AiRequestPriority::HardScript);
            CHECK(!value.IsResourceLocked());
            CHECK(value.Status() == PathFollowingStatus::Moving);

            value.LockResource(AiRequestPriority::Logic);
            CHECK(value.Status() == PathFollowingStatus::Paused);
            value.ForceUnlockResource();
            CHECK(!value.IsResourceLocked());
            CHECK(value.Status() == PathFollowingStatus::Moving);
            value.PauseMove();
            value.ForceUnlockResource();
            CHECK(value.Status() == PathFollowingStatus::Paused);
            value.ResumeMove();
        }));
    fixture.Frames(2);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);

    // 잠긴 동안 새 요청은 거절한다(UE PFC:356 — Idle에서 잠근 경우 포함).
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            value.AbortMove({}, PathFollowingResultFlags::UserAbort);
            CHECK(value.Status() == PathFollowingStatus::Idle);
            value.LockResource(AiRequestPriority::Logic);
        }));
    const AiRequestId locked = Request(world, agent, AiMoveRequest::ToLocation(end),
                                       MakePath(fixture.allocator, {FeetOf(world, agent), end}));
    CHECK(!locked.IsValid());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
    CHECK(world.With<PathFollowingComponent>(agent.pathFollowing,
                                             [](PathFollowingComponent& value) noexcept {
                                                 value.ClearResourceLock(AiRequestPriority::Logic);
                                             }));
    CHECK(Request(world, agent, AiMoveRequest::ToLocation(end),
                  MakePath(fixture.allocator, {FeetOf(world, agent), end}))
              .IsValid());
}

// 39.4절: 이동이 경로 추종을 멈출 수 없으면(떨어지는 중) 도착 판정·멈출 때 속도 지우기를 하지
// 않는다(UE HasMovementAuthority = CanStopPathFollowing). 다시 멈출 수 있으면 그 Tick에 도착한다.
TEST(PathFollowing_MovementAuthority) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const Vec3d end(1000.0, 0.0, 0.0);
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {Vec3d(), end}))
                .IsValid());
    fixture.Frames(3);
    const Vec3d velocity = VelocityOf(world, agent);
    REQUIRE(velocity.x > 0.0);
    REQUIRE(world.With<RecordingMovement>(
        agent.movement, [](RecordingMovement& value) noexcept { value.canStop = false; }));
    // 권한이 없으면 Pause가 속도를 지우지 않는다.
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            value.PauseMove();
            CHECK(value.Status() == PathFollowingStatus::Paused);
            value.ResumeMove();
        }));
    CHECK(VelocityOf(world, agent).x > 0.0);
    // 목표에 있어도 권한이 없으면 끝내지 않는다.
    TeleportFeet(world, agent, end);
    fixture.Frames(2);
    CHECK(record.count == 0);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    REQUIRE(world.With<RecordingMovement>(
        agent.movement, [](RecordingMovement& value) noexcept { value.canStop = true; }));
    TeleportFeet(world, agent, end);
    fixture.Frames(1);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
}

// 39.4절: 이동 컴포넌트가 사라지면 원점을 발 위치로 쓰지 않고 InvalidPath로 끝낸다(UE PFC:983).
TEST(PathFollowing_LostMovementComponentAborts) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d(500.0, 0.0, 0.0));
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    // 목표가 원점이라 원점을 발 위치로 대신하면 거짓 Success가 난다.
    const Vec3d end(0.0, 0.0, 0.0);
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {Vec3d(500.0, 0.0, 0.0), end}))
                .IsValid());
    fixture.Frames(1);
    REQUIRE(world.DestroyComponent(agent.movement));
    fixture.Frames(3);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::InvalidPath));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
}

// 39.4절: 새 요청은 옛 요청을 Aborted·NewRequest로 끝내고 속도를 둔다. AbortMove는 id가 다르면
// 무시하고, 맞으면 UserAbort 표지(코드 표지는 뺀다)로 끝내며 속도를 0으로 한다. 즉시 끝내기는 진행
// 중 요청을 NewRequest로 끝낸 뒤 새 id로 끝낸다.
TEST(PathFollowing_NewRequestAndAbort) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const Vec3d end(1000.0, 0.0, 0.0);
    const AiRequestId first = Request(world, agent, AiMoveRequest::ToLocation(end),
                                      MakePath(fixture.allocator, {Vec3d(), end}));
    fixture.Frames(3);
    const Vec3d velocity = VelocityOf(world, agent);
    CHECK(velocity.x > 0.0);
    const AiRequestId second = Request(world, agent, AiMoveRequest::ToLocation(end),
                                       MakePath(fixture.allocator, {FeetOf(world, agent), end}));
    CHECK(second.IsValid() && !(second == first));
    REQUIRE(record.count == 1);
    CHECK(record.lastId == first);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::NewRequest));
    CHECK(NearVector(VelocityOf(world, agent), velocity));
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);

    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            value.AbortMove({}, PathFollowingResultFlags::UserAbort, first);
            CHECK(value.Status() == PathFollowingStatus::Moving);
            value.AbortMove({},
                            static_cast<uint16>(PathFollowingResultFlags::UserAbort |
                                                PathFollowingResultFlags::Success),
                            second);
        }));
    REQUIRE(record.count == 2);
    CHECK(record.lastId == second);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.flags == PathFollowingResultFlags::UserAbort);
    CHECK(NearVector(VelocityOf(world, agent), Vec3d()));

    const AiRequestId third = Request(world, agent, AiMoveRequest::ToLocation(end),
                                      MakePath(fixture.allocator, {FeetOf(world, agent), end}));
    REQUIRE(third.IsValid());
    auto immediate = world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            return value.RequestMoveWithImmediateFinish(PathFollowingResultCode::Success);
        });
    REQUIRE(immediate);
    REQUIRE(record.count == 4);
    CHECK(record.previousId == third);
    CHECK(record.previous.HasFlag(PathFollowingResultFlags::NewRequest));
    CHECK(record.lastId == immediate.Value());
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
}

// 39.4절: 목표 Actor 요청은 마지막 구간에서 목적지를 그 Actor 위치로 바꾼다. Pawn이 목표 Actor와
// 부딪히면(actorHit) 다음 Tick에 성공이고, 다른 Actor와 부딪힌 것은 무시한다.
TEST(PathFollowing_GoalActorLastSegmentAndCollision) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const Vec3d markerAt(400.0, 100.0, 0.0);
    auto marker = world.SpawnActor<Actor>();
    auto bystander = world.SpawnActor<Actor>();
    REQUIRE(marker && bystander);
    auto markerRoot = world.AddComponent<SceneComponent>(marker.Value());
    REQUIRE(markerRoot);
    CHECK(world.With<SceneComponent>(markerRoot.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(markerAt);
    }));
    CHECK(world.With<Actor>(marker.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(markerRoot.Value());
    }));

    REQUIRE(Request(world, agent, AiMoveRequest::ToActor(marker.Value()),
                    MakePath(fixture.allocator,
                             {Vec3d(), Vec3d(200.0, 0.0, 0.0), Vec3d(400.0, 0.0, 0.0)}))
                .IsValid());
    bool sawGoalDestination = false;
    for (int frame = 0; frame < MaxMoveFrames && record.count == 0; ++frame) {
        fixture.Frames(1);
        auto target = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& value) noexcept { return value.CurrentTargetLocation(); });
        if (target && target.Value().HasValue() && NearVector(target.Value().Value(), markerAt)) {
            sawGoalDestination = true;
        }
    }

    CHECK(sawGoalDestination);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(Distance2D(FeetOf(world, agent), markerAt) <= DefaultRadius + AgentReach);

    // 목표에서 먼 곳으로 옮겨(마지막 구간이 목표로 바뀌어도 몇 프레임 안에 닿지 않는다) 부딪힘을
    // 알린다.
    const Vec3d far(-1000.0, 0.0, 0.0);
    TeleportFeet(world, agent, far);
    REQUIRE(Request(world, agent, AiMoveRequest::ToActor(marker.Value()),
                    MakePath(fixture.allocator, {far, Vec3d(2000.0, 0.0, 0.0)}))
                .IsValid());
    const auto hit = [&](ObjectHandle other) noexcept {
        CHECK(world.With<Actor>(agent.pawn, [&](Actor& actor) noexcept {
            actor.actorHit.Broadcast({world.Objects(), world.Access(), agent.pawn},
                                     WeakObjectRef<Actor>(agent.pawn), WeakObjectRef<Actor>(other),
                                     Vec3d(), HitResult());
        }));
    };
    hit(bystander.Value());
    fixture.Frames(1);
    CHECK(record.count == 1);
    hit(marker.Value());
    fixture.Frames(1);
    REQUIRE(record.count == 2);
    CHECK(record.last.code == PathFollowingResultCode::Success);
}

// 39.4절: 멈춘 agent의 이른 도착 판정 — 점·Actor·Pawn 목표, 판정 방식별 반경 몫, 높이, 기본 반경,
// 요청 표지.
TEST(PathFollowing_ReachTests) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    const ObjectHandle nearPawn = SpawnCapsulePawn(world, Vec3d(30.0, 0.0, 0.0));
    const ObjectHandle midPawn = SpawnCapsulePawn(world, Vec3d(-60.0, 0.0, 0.0));
    auto marker = world.SpawnActor<Actor>();
    REQUIRE(!nearPawn.IsNull() && !midPawn.IsNull() && marker);
    auto markerRoot = world.AddComponent<SceneComponent>(marker.Value());
    REQUIRE(markerRoot);
    CHECK(world.With<SceneComponent>(markerRoot.Value(), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(Vec3d(0.0, 30.0, 0.0));
    }));
    CHECK(world.With<Actor>(marker.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(markerRoot.Value());
    }));

    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            using Mode = PathFollowingReachMode;
            // 점: agent 몫 34 × 1.1 = 37.4.
            CHECK(value.HasReached(Vec3d(37.0, 0.0, 0.0), Mode::OverlapAgent, 0.0));
            CHECK(!value.HasReached(Vec3d(38.0, 0.0, 0.0), Mode::OverlapAgent, 0.0));
            CHECK(value.HasReached(Vec3d(5.0, 0.0, 0.0), Mode::ExactLocation, 5.0));
            CHECK(!value.HasReached(Vec3d(5.5, 0.0, 0.0), Mode::ExactLocation, 5.0));
            CHECK(!value.HasReached(Vec3d(5.5, 0.0, 0.0), Mode::OverlapGoal, 5.0));
            // 높이: 88 × 1.05 = 92.4.
            CHECK(value.HasReached(Vec3d(0.0, 0.0, 92.0), Mode::OverlapAgent, 0.0));
            CHECK(!value.HasReached(Vec3d(0.0, 0.0, 93.0), Mode::OverlapAgent, 0.0));
            // −1은 기본 반경 3.4다.
            CHECK(value.HasReached(Vec3d(3.0, 0.0, 0.0), Mode::ExactLocation));
            CHECK(!value.HasReached(Vec3d(4.0, 0.0, 0.0), Mode::ExactLocation));

            // Pawn 목표: 목표 반경 34(OverlapGoal·OverlapAgentAndGoal), nav agent 위치 기준.
            CHECK(value.HasReached(midPawn, Mode::OverlapAgentAndGoal, 0.0));
            CHECK(!value.HasReached(midPawn, Mode::OverlapGoal, 0.0));
            CHECK(!value.HasReached(midPawn, Mode::OverlapAgent, 0.0));
            CHECK(value.HasReached(nearPawn, Mode::OverlapGoal, 0.0));
            CHECK(value.HasReached(nearPawn, Mode::OverlapAgent, 0.0));
            CHECK(!value.HasReached(nearPawn, Mode::ExactLocation, 0.0));
            // Pawn이 아닌 Actor는 위치·반경 0이다.
            CHECK(value.HasReached(marker.Value(), Mode::OverlapAgentAndGoal, 0.0));
            CHECK(!value.HasReached(marker.Value(), Mode::ExactLocation, 0.0));

            // 요청: 표지 둘로 판정 방식을 고른다(기본 반경 3.4 + 37.4).
            AiMoveRequest request = AiMoveRequest::ToLocation(Vec3d(30.0, 0.0, 0.0));
            CHECK(value.HasReached(request));
            request.reachTestIncludesAgentRadius = false;
            CHECK(!value.HasReached(request));
            CHECK(value.HasReached(AiMoveRequest::ToActor(nearPawn)));
            CHECK(!value.HasReached(AiMoveRequest()));
        }));

    // 파괴된 목표는 닿지 않는다.
    REQUIRE(world.DestroyActor(nearPawn));
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            CHECK(!value.HasReached(nearPawn, PathFollowingReachMode::OverlapAgentAndGoal, 0.0));
        }));
}

// 진단용 도착 값은 실제 판정과 같은 목표와 여유를 쓴다(Docs/Design/AiRuntime 15.2절).
TEST(PathFollowing_ReachTestExplainsTheDecision) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    const auto read = [&]() noexcept {
        const auto test = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& value) noexcept { return value.ReachTest(); });
        return test ? test.Value() : Optional<PathFollowingReachTest>();
    };
    CHECK(!read().HasValue());

    const Vec3d corner(400.0, 0.0, 0.0);
    const Vec3d end(400.0, 300.0, 0.0);
    AiMoveRequest request = AiMoveRequest::ToLocation(end);
    REQUIRE(Request(world, agent, request, MakePath(fixture.allocator, {Vec3d(), corner, end}))
                .IsValid());
    // 가운데 구간: 구간의 끝을 기본 반경 + agent 몫으로 본다.
    Optional<PathFollowingReachTest> test = read();
    REQUIRE(test.HasValue());
    CHECK(Near(test.Value().dot, 1.0) && Near(test.Value().distance, 400.0));
    CHECK(Near(test.Value().height, 0.0));
    CHECK(!test.Value().hasPassed && test.Value().isTooFar && !test.Value().isHeightTooFar);

    // 구간의 끝을 지나쳤다. 높이의 여유는 88 × 1.05다.
    TeleportFeet(world, agent, Vec3d(500.0, 0.0, 95.0));
    test = read();
    REQUIRE(test.HasValue());
    CHECK(test.Value().dot < 0.0 && test.Value().hasPassed);
    CHECK(Near(test.Value().distance, 100.0) && Near(test.Value().height, 95.0));
    CHECK(test.Value().isHeightTooFar);
    TeleportFeet(world, agent, Vec3d());

    // 마지막 구간: 요청의 반경과 표지를 쓴다. 값은 HasReached와 같은 답을 낸다.
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            value.AbortMove(ObjectHandle(), PathFollowingResultFlags::ForcedScript);
        }));
    request.acceptanceRadius = 50.0;
    REQUIRE(Request(world, agent, request, MakePath(fixture.allocator, {Vec3d(), end})).IsValid());
    struct Sample {
        double distance = 0.0;
        bool includesAgent = false;
    };
    // agent 몫은 34 × 1.1 = 37.4다.
    for (const Sample& sample :
         {Sample{49.0, false}, Sample{51.0, false}, Sample{87.0, true}, Sample{88.0, true}}) {
        request.reachTestIncludesAgentRadius = sample.includesAgent;
        TeleportFeet(world, agent, Vec3d());
        REQUIRE(
            Request(world, agent, request, MakePath(fixture.allocator, {Vec3d(), end})).IsValid());
        TeleportFeet(world, agent, end - Vec3d(0.0, sample.distance, 0.0));
        test = read();
        REQUIRE(test.HasValue());
        CHECK(Near(test.Value().distance, sample.distance));
        const auto reached = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [&](PathFollowingComponent& value) noexcept { return value.HasReached(request); });
        REQUIRE(reached);
        CHECK(reached.Value() == !test.Value().isTooFar);
    }

    // 멈추면 비었다.
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept { value.PauseMove(); }));
    CHECK(!read().HasValue());
}

// 39.4절: 설정 setter는 음수·비유한을 거절하고 값은 그대로다.
TEST(PathFollowing_SettersValidate) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            CHECK(value.SetBlockDetection(-1.0, 0.5, 10).Error() == ErrorCode::InvalidArgument);
            CHECK(value.SetBlockDetection(10.0, nan, 10).Error() == ErrorCode::InvalidArgument);
            CHECK(value.SetPreciseReachThreshold(-1.0, 1.0).Error() == ErrorCode::InvalidArgument);
            CHECK(value.SetPreciseReachThreshold(1.0, nan).Error() == ErrorCode::InvalidArgument);
            CHECK(
                Near(value.MinAgentRadiusPct(), PathFollowingComponent::DefaultMinAgentRadiusPct));
            CHECK(value.SetPreciseReachThreshold(2.0, 3.0));
            CHECK(Near(value.MinAgentRadiusPct(), 2.0) && Near(value.MinAgentHalfHeightPct(), 3.0));
            CHECK(value.SetPathPointAcceptanceRadius(-1.0).Error() == ErrorCode::InvalidArgument);
            CHECK(value.SetNavLinkAcceptanceRadius(nan).Error() == ErrorCode::InvalidArgument);
            CHECK(value.SetPathPointAcceptanceRadius(5.0));
            CHECK(value.SetNavLinkAcceptanceRadius(7.0));
            CHECK(value.UsesBlockDetection() && value.MovesToGoalOnLastSegment());
            CHECK(!value.MovesToGoalClampedToNavigation());
        }));
}

// 39.4절: navmesh 경로(통로)는 경로 위에서 끝까지 가고, 멈춘 뒤 navmesh 밖으로 옮기면 재개가
// OffPath로 끝낸다.
TEST(PathFollowing_OnNavmeshOffPath) {
    FinishRecord record;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationWorldSubsystem* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    // 바닥 상자와 경계 volume을 두고 짓는다(Static World — 그 뒤 Pawn은 navmesh를 바꾸지 않는다).
    auto floor = world.SpawnActor<Actor>();
    REQUIRE(floor);
    auto box = world.AddComponent<BoxComponent>(floor.Value());
    REQUIRE(box);
    CHECK(world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(FloorHalf, FloorHalf, SlabHalfZ)).IsOk() &&
               value.SetRelativeLocation(Vec3d(0.0, 0.0, -SlabHalfZ)).IsOk();
    }));
    CHECK(world.With<Actor>(
        floor.Value(), [&](Actor& actor) noexcept { return actor.SetRootComponent(box.Value()); }));
    auto volume = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)));
    REQUIRE(volume);
    REQUIRE(navigation->Rebuild());

    const Vec3d start(-300.0, NavLineY, 0.0);
    const Vec3d end(300.0, NavLineY, 0.0);
    const Agent agent = SpawnAgent(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    const auto findPath = [&](const Vec3d& from, const Vec3d& to) noexcept {
        NavPathQuery query;
        query.start = from;
        query.end = to;
        NavPathResult found = navigation->FindPath(query);
        CHECK(found.result == NavQueryResult::Success);
        CHECK(!found.path.corridor.IsEmpty());
        return Move(found.path);
    };

    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end), findPath(start, end)).IsValid());
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            CHECK(!value.HasDirectPath());
            CHECK(value.IsOnPath());
            CHECK(value.CurrentNavLocation().polyRef != InvalidNavPolyRef);
        }));
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);

    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(start),
                    findPath(FeetOf(world, agent), start))
                .IsValid());
    fixture.Frames(3);
    CHECK(world.With<AiController>(agent.ai,
                                   [](AiController& value) noexcept { CHECK(value.PauseMove()); }));
    TeleportFeet(world, agent, FeetOf(world, agent) + Vec3d(0.0, 0.0, OffNavmeshHeight));
    CHECK(world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { CHECK(value.ResumeMove()); }));
    REQUIRE(record.count == 2);
    CHECK(record.last.code == PathFollowingResultCode::OffPath);
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Idle);
}

// smart link(AiRuntime 10.6절 — UE StartUsingCustomLink·FinishUsingCustomLink·OnPathFinished·
// HasReachedCurrentTarget): link 시작 점에 들면 NavLinkProxy가 움직이는 Pawn과 link 끝 점을
// 알리고 link가 사용자 이동을 맡는다(경로 추종은 멈추지 않는다 — UE와 같다). ResumePathFollowing이
// link를 끝낸다. 요청이 끝나도 link를 끝낸다. 사용자 도착 조건 link는 닫혀 있는 동안 다음 구간으로
// 넘기지 않고 link 시작·끝 점으로 묻는다.
TEST(PathFollowing_CustomLinkMove) {
    FinishRecord record;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    NavigationSystem* navigation = world.GetNavigationSystem();
    REQUIRE(navigation != nullptr);
    const Agent agent = SpawnAgent(world, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(!agent.pathFollowing.IsNull());
    Record(world, agent, record);
    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    auto smart = world.With<NavLinkProxy>(proxy.Value(), [](NavLinkProxy& value) noexcept {
        return value.SmartLinkComponentHandle();
    });
    REQUIRE(smart);
    const ObjectHandle link = smart.Value();
    auto linkId = world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { return value.NavLinkCustomId(); });
    REQUIRE(linkId && linkId.Value().IsValid());
    CHECK(navigation->CustomLink(linkId.Value()) == link);

    struct Reached {
        int32 count = 0;
        ObjectHandle agent;
        Vec3d destination;
    } reached;
    Reached* const sink = &reached;
    CHECK(world.With<NavLinkProxy>(proxy.Value(), [sink](NavLinkProxy& value) noexcept {
        CHECK(value.onSmartLinkReached
                  .TryAddLambda([sink](WeakObjectRef<Actor> mover, Vec3d destination) noexcept {
                      ++sink->count;
                      sink->agent = mover.Handle();
                      sink->destination = destination;
                  })
                  .IsOk());
    }));

    // 시작 → link 시작(200) → link 끝(400) → 목표(600).
    const Vec3d linkStart(200.0, NavLineY, 0.0);
    const Vec3d linkEnd(400.0, NavLineY, 0.0);
    const Vec3d goal(600.0, NavLineY, 0.0);
    auto makeLinkPath = [&](NavLinkId id) noexcept {
        NavPath path =
            MakePath(fixture.allocator, {Vec3d(0.0, NavLineY, 0.0), linkStart, linkEnd, goal});
        path.points[1].flags = NavPathPointOffMeshLink;
        path.points[1].customLinkId = id;
        return path;
    };
    auto current = [&]() noexcept {
        auto value = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& follower) noexcept { return follower.CurrentCustomLink(); });
        return value ? value.Value() : ObjectHandle();
    };
    auto moving = [&]() noexcept {
        auto value = world.With<NavLinkProxy>(proxy.Value(), [](NavLinkProxy& linkProxy) noexcept {
            return linkProxy.HasMovingAgents();
        });
        return value && value.Value();
    };

    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(goal), makeLinkPath(linkId.Value()))
                .IsValid());
    for (int frame = 0; frame < MaxMoveFrames && reached.count == 0; ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(reached.count == 1);
    CHECK(reached.agent == agent.pawn);
    CHECK(NearVector(reached.destination, linkEnd));
    CHECK(current() == link);
    CHECK(moving());
    CHECK(StatusOf(world, agent) == PathFollowingStatus::Moving);
    CHECK(world.With<NavLinkProxy>(proxy.Value(), [&](NavLinkProxy& value) noexcept {
        value.ResumePathFollowing(agent.pawn);
    }));
    CHECK(current().IsNull());
    CHECK(!moving());
    RunUntilIdle(fixture, world, agent);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Success);
    CHECK(reached.count == 1);

    // 요청이 끝나면(중단) link를 끝낸다.
    TeleportFeet(world, agent, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(goal), makeLinkPath(linkId.Value()))
                .IsValid());
    for (int frame = 0; frame < MaxMoveFrames && reached.count == 1; ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(reached.count == 2);
    CHECK(current() == link);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [&](PathFollowingComponent& value) noexcept { value.AbortMove(agent.ai, 0); }));
    CHECK(current().IsNull());
    CHECK(!moving());

    // 등록되지 않은 id는 알림 없이 지나간다.
    TeleportFeet(world, agent, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(goal),
                    makeLinkPath(NavLinkId{linkId.Value().value + 1}))
                .IsValid());
    RunUntilIdle(fixture, world, agent);
    CHECK(reached.count == 2);
    CHECK(current().IsNull());

    // 사용자 도착 조건: 닫혀 있으면 link 시작 구간에서 넘어가지 않는다.
    auto gateActor = world.SpawnActor<NavLinkProxy>();
    REQUIRE(gateActor);
    auto gateAdded = world.AddComponent<ReachGateLink>(gateActor.Value());
    REQUIRE(gateAdded);
    const ObjectHandle gate = gateAdded.Value();
    auto gateId = world.With<ReachGateLink>(
        gate, [](ReachGateLink& value) noexcept { return value.NavLinkCustomId(); });
    REQUIRE(gateId && gateId.Value().IsValid());
    TeleportFeet(world, agent, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(goal), makeLinkPath(gateId.Value()))
                .IsValid());
    fixture.Frames(MaxMoveFrames / 2);
    auto next = world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { return value.NextPathIndex(); });
    REQUIRE(next);
    CHECK(next.Value() == 1);
    CHECK(world.With<ReachGateLink>(gate, [&](ReachGateLink& value) noexcept {
        CHECK(value.asks > 0u);
        CHECK(NearVector(value.lastStart, linkStart));
        CHECK(NearVector(value.lastEnd, linkEnd));
        value.open = true;
    }));
    fixture.Frames(2);
    next = world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { return value.NextPathIndex(); });
    REQUIRE(next);
    CHECK(next.Value() >= 2);
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [&](PathFollowingComponent& value) noexcept { value.AbortMove(agent.ai, 0); }));
}

// smart link 바꾸기(AiRuntime 10.6절 — UE StartUsingCustomLink): 사용자 이동 중에 다음 link를
// 시작하면 앞 link를 강제로 끝내고, 등록되지 않은 id(null link)도 앞 link를 끝낸다. 처리기 없는
// link는 알림만이라 지금 link가 비지만 움직이는 agent로 남는다(UE와 같다). 처리기 안에서 바로
// ResumePathFollowing을 불러도 link가 끝난다.
TEST(PathFollowing_CustomLinkSwitching) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(!agent.pathFollowing.IsNull());
    struct SmartLinkPair {
        ObjectHandle proxy;
        ObjectHandle link;
        NavLinkId id;
    };
    auto spawnProxy = [&]() noexcept {
        SmartLinkPair pair;
        auto proxy = world.SpawnActor<NavLinkProxy>();
        if (!proxy) {
            return pair;
        }

        pair.proxy = proxy.Value();
        auto smart = world.With<NavLinkProxy>(pair.proxy, [](NavLinkProxy& value) noexcept {
            return value.SmartLinkComponentHandle();
        });
        pair.link = smart ? smart.Value() : ObjectHandle();
        auto id = world.With<NavLinkCustomComponent>(
            pair.link,
            [](NavLinkCustomComponent& value) noexcept { return value.NavLinkCustomId(); });
        pair.id = id ? id.Value() : NavLinkId{};
        return pair;
    };
    const SmartLinkPair first = spawnProxy();
    const SmartLinkPair second = spawnProxy();
    REQUIRE(first.id.IsValid() && second.id.IsValid());
    // 처리기 없는 link다(proxy가 아닌 Actor의 컴포넌트).
    auto plainActor = world.SpawnActor<NavLinkProxy>();
    REQUIRE(plainActor);
    auto plainAdded = world.AddComponent<NavLinkCustomComponent>(plainActor.Value());
    REQUIRE(plainAdded);
    const ObjectHandle plain = plainAdded.Value();
    auto plainId = world.With<NavLinkCustomComponent>(
        plain, [](NavLinkCustomComponent& value) noexcept { return value.NavLinkCustomId(); });
    REQUIRE(plainId && plainId.Value().IsValid());

    auto current = [&]() noexcept {
        auto value = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& follower) noexcept { return follower.CurrentCustomLink(); });
        return value ? value.Value() : ObjectHandle();
    };
    auto movingOn = [&](ObjectHandle link) noexcept {
        auto value = world.With<NavLinkCustomComponent>(
            link,
            [](NavLinkCustomComponent& component) noexcept { return component.HasMovingAgents(); });
        return value && value.Value();
    };
    auto nextIndex = [&]() noexcept {
        auto value = world.With<PathFollowingComponent>(
            agent.pathFollowing,
            [](PathFollowingComponent& follower) noexcept { return follower.NextPathIndex(); });
        return value ? value.Value() : int64{-1};
    };
    // 점 i(1부터)가 ids[i − 1] link 시작이고 x 간격 200인 직선 경로다.
    auto linkPath = [&](std::initializer_list<NavLinkId> ids) noexcept {
        NavPath path(fixture.allocator);
        CHECK(path.points.TryPushBack(NavPathPoint{Vec3d(0.0, NavLineY, 0.0)}));
        double x = 0.0;
        for (const NavLinkId id : ids) {
            x += 200.0;
            NavPathPoint point{Vec3d(x, NavLineY, 0.0)};
            point.flags = NavPathPointOffMeshLink;
            point.customLinkId = id;
            CHECK(path.points.TryPushBack(point));
        }

        CHECK(path.points.TryPushBack(NavPathPoint{Vec3d(x + 200.0, NavLineY, 0.0)}));
        return path;
    };
    // 점 index를 시작으로 하는 구간에 들 때까지 돈다.
    auto runUntilSegment = [&](int64 index) noexcept {
        for (int frame = 0; frame < MaxMoveFrames && nextIndex() <= index; ++frame) {
            fixture.Frames(1);
        }
    };

    // 첫 link 사용자 이동 중 둘째 link가 시작하면 첫 link를 끝낸다.
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(Vec3d(600.0, NavLineY, 0.0)),
                    linkPath({first.id, second.id}))
                .IsValid());
    runUntilSegment(1);
    CHECK(current() == first.link);
    CHECK(movingOn(first.link));
    runUntilSegment(2);
    CHECK(current() == second.link);
    CHECK(!movingOn(first.link));
    CHECK(movingOn(second.link));
    RunUntilIdle(fixture, world, agent);
    CHECK(current().IsNull());
    CHECK(!movingOn(second.link));

    // 등록되지 않은 id(null link)도 앞 link를 끝낸다.
    TeleportFeet(world, agent, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(Vec3d(600.0, NavLineY, 0.0)),
                    linkPath({first.id, NavLinkId{0xfffffff0u}}))
                .IsValid());
    runUntilSegment(1);
    CHECK(current() == first.link);
    runUntilSegment(2);
    CHECK(current().IsNull());
    CHECK(!movingOn(first.link));
    RunUntilIdle(fixture, world, agent);

    // 처리기 없는 link는 알림만이다(지금 link는 비고 움직이는 agent로 남는다 — UE와 같다).
    TeleportFeet(world, agent, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(Vec3d(400.0, NavLineY, 0.0)),
                    linkPath({plainId.Value()}))
                .IsValid());
    runUntilSegment(1);
    CHECK(current().IsNull());
    CHECK(movingOn(plain));
    RunUntilIdle(fixture, world, agent);

    // 처리기 안에서 바로 ResumePathFollowing을 부른다(재진입).
    struct Reentry {
        World* world = nullptr;
        ObjectHandle proxy;
        int32 count = 0;
    } reentry{&world, first.proxy, 0};
    Reentry* const sink = &reentry;
    CHECK(world.With<NavLinkProxy>(first.proxy, [sink](NavLinkProxy& value) noexcept {
        CHECK(value.onSmartLinkReached
                  .TryAddLambda([sink](WeakObjectRef<Actor> mover, Vec3d) noexcept {
                      ++sink->count;
                      CHECK(sink->world->With<NavLinkProxy>(
                          sink->proxy, [&](NavLinkProxy& linkProxy) noexcept {
                              linkProxy.ResumePathFollowing(mover.Handle());
                          }));
                  })
                  .IsOk());
    }));
    TeleportFeet(world, agent, Vec3d(0.0, NavLineY, 0.0));
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(Vec3d(400.0, NavLineY, 0.0)),
                    linkPath({first.id}))
                .IsValid());
    runUntilSegment(1);
    CHECK(reentry.count == 1);
    CHECK(current().IsNull());
    CHECK(!movingOn(first.link));
    CHECK(RunUntilIdle(fixture, world, agent) < MaxMoveFrames);
}

// AiRuntime 4.10절: 이동이 끝나면 주인 Controller의 brain에 MoveFinished(보낸 경로 추종·요청 id·
// 성공 여부·결과 표지 하위 8 bit)를 보낸다. brain은 다음 처리 때 관찰자에 보낸다.
TEST(PathFollowing_MoveFinishedMessage) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Agent agent = SpawnAgent(world, Vec3d());
    REQUIRE(!agent.pathFollowing.IsNull());
    auto brain = world.AddComponent<MessageBrain>(agent.ai);
    REQUIRE(brain);
    NamePool* names = world.Objects().Names();
    REQUIRE(names != nullptr);
    auto moveFinished = names->TryIntern(AiMessageNames::MoveFinished);
    REQUIRE(moveFinished);

    AiMessage received;
    int32 count = 0;
    REQUIRE(world.With<MessageBrain>(brain.Value(), [&](MessageBrain& value) noexcept {
        return value
            .RegisterMessageObserver(moveFinished.Value(), AiRequestId::Invalid(),
                                     AiMessageObserver::CreateLambda(
                                         [&](BrainComponent&, const AiMessage& message) noexcept {
                                             received = message;
                                             ++count;
                                         }))
            .IsOk();
    }));

    const Vec3d end(1000.0, 0.0, 0.0);
    const AiRequestId id = Request(world, agent, AiMoveRequest::ToLocation(end),
                                   MakePath(fixture.allocator, {Vec3d(), end}));
    REQUIRE(id.IsValid());
    CHECK(world.With<PathFollowingComponent>(
        agent.pathFollowing, [&](PathFollowingComponent& value) noexcept {
            value.AbortMove({}, PathFollowingResultFlags::UserAbort, id);
        }));
    CHECK(count == 0);
    CHECK(world.With<MessageBrain>(brain.Value(), [](MessageBrain& value) noexcept {
        CHECK(value.PendingMessageCount() == 1);
        CHECK(value.Process());
    }));
    REQUIRE(count == 1);
    CHECK(received.messageName == moveFinished.Value());
    CHECK(received.sender == agent.pathFollowing);
    CHECK(received.requestId == id);
    CHECK(received.status == AiMessageStatus::Failure);
    CHECK(received.messageFlags == PathFollowingResultFlags::UserAbort);
}

// EngineRuntime 42.5.2절(CM16b1): 같은 이동에 다른 경로 추종을 걸면 나중 것이 갖고 옛 것은 연결을
// 잃는다(Warning — UE는 조용히 나중 것이 이긴다).
TEST(PathFollowing_SecondFollowerTakesOverMovement) {
    FinishRecord record;
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    Agent agent = SpawnAgent(world, Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!agent.pathFollowing.IsNull() && !agent.movement.IsNull());
    Record(world, agent, record);
    const Vec3d end(500.0, 0.0, 0.0);
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {Vec3d(0.0, 0.0, 0.0), end}))
                .IsValid());
    auto second = world.AddComponent<PathFollowingComponent>(agent.pawn);
    REQUIRE(second);
    REQUIRE(world
                .With<PathFollowingComponent>(second.Value(),
                                              [&](PathFollowingComponent& value) noexcept {
                                                  value.SetNavMovement(agent.movement);
                                                  return value.NavMovement() == agent.movement;
                                              })
                .Value());
    CHECK(world
              .With<NavMovementComponent>(agent.movement,
                                          [&](NavMovementComponent& value) noexcept {
                                              return value.PathFollowingAgent() == second.Value();
                                          })
              .Value());
    CHECK(world
              .With<PathFollowingComponent>(agent.pathFollowing,
                                            [](PathFollowingComponent& value) noexcept {
                                                return value.NavMovement().IsNull();
                                            })
              .Value());
    // 밀려난 쪽의 진행 중 이동은 다음 Tick에 InvalidPath로 끝난다(42.5.2절).
    fixture.Frames(1);
    REQUIRE(record.count == 1);
    CHECK(record.last.code == PathFollowingResultCode::Aborted);
    CHECK(record.last.HasFlag(PathFollowingResultFlags::InvalidPath));
    // 밀려난 쪽이 다시 요청하면 이동을 다시 찾아 되가져간다(새 쪽 연결이 끊긴다).
    REQUIRE(Request(world, agent, AiMoveRequest::ToLocation(end),
                    MakePath(fixture.allocator, {FeetOf(world, agent), end}))
                .IsValid());
    CHECK(world
              .With<NavMovementComponent>(agent.movement,
                                          [&](NavMovementComponent& value) noexcept {
                                              return value.PathFollowingAgent() ==
                                                     agent.pathFollowing;
                                          })
              .Value());
    CHECK(world
              .With<PathFollowingComponent>(second.Value(),
                                            [](PathFollowingComponent& value) noexcept {
                                                return value.NavMovement().IsNull();
                                            })
              .Value());
}

} // namespace gameplay_path_following_tests_file
