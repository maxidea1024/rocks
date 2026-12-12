#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 경로 추종 이동 접점 시험이다(Docs/Design/EngineRuntime 39.2절, CR39a): 발 위치·충돌 원기둥·agent
// 크기·제동 거리·멈춤 알림·떨어짐/착지 알림·눈 높이·Pawn 이동 Tick 간선.
using namespace rocks;
namespace gameplay_path_following_agent_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-4;
constexpr double FloorHalfExtent = 2000.0;
constexpr double FloorHalfThickness = 50.0;
// 바닥(윗면 z 0) 위 capsule 중심 높이다(반 높이 88 + 평균 바닥 거리).
constexpr double StandHeight =
    Character::DefaultCapsuleHalfHeight +
    (CharacterMovementComponent::MinFloorDist + CharacterMovementComponent::MaxFloorDist) * 0.5;
// 떨어져 착지하기를 기다리는 최대 프레임이다(100 cm 낙하는 30프레임 안쪽).
constexpr int MaxLandingFrames = 120;
// Tick 우선순위다(간선이 없으면 Controller보다 먼저 돈다).
constexpr int32 EarlyPriority = -100;
constexpr int32 LessEarlyPriority = -50;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

// --- Tick 기록 ---

constexpr int32 MaxEvents = 16;
const char* events[MaxEvents] = {};
int32 eventCount = 0;

void Record(const char* name) noexcept {
    if (eventCount < MaxEvents) {
        events[eventCount] = name;
        ++eventCount;
    }
}

void ResetEvents() noexcept {
    eventCount = 0;
}

template <int32 Count>
bool EventsAre(const char* const (&expected)[Count]) noexcept {
    if (eventCount != Count) {
        return false;
    }

    for (int32 index = 0; index < Count; ++index) {
        const char* actual = events[index];
        const char* wanted = expected[index];
        while (*actual != '\0' && *actual == *wanted) {
            ++actual;
            ++wanted;
        }

        if (*actual != *wanted) {
            return false;
        }
    }

    return true;
}

// 경로 추종 hook 수다.
struct AgentCounts {
    int32 unableToMove = 0;
    ObjectHandle lastInstigator;
    int32 startedFalling = 0;
    int32 landed = 0;
};

// 경로 추종 hook을 세는 컴포넌트다.
class CountingPathAgent final : public PathFollowingAgentComponent {
    ROCKS_NATIVE_TYPE(CountingPathAgent, PathFollowingAgentComponent, 0x4d82c1f7a3e95b06ull,
                      0xb17e3a0c5d29f684ull)

public:
    explicit CountingPathAgent(Allocator& allocator) noexcept
        : PathFollowingAgentComponent(allocator) {
    }

    void OnUnableToMove(ObjectHandle instigator) noexcept override {
        ++counts.unableToMove;
        counts.lastInstigator = instigator;
    }

    void OnStartedFalling() noexcept override {
        ++counts.startedFalling;
    }

    void OnLanded() noexcept override {
        ++counts.landed;
    }

    AgentCounts counts;
};

// OnTick을 남기는 Floating 이동이다(이름은 tag로 고른다).
class RecordingMovement final : public FloatingPawnMovement {
    ROCKS_NATIVE_TYPE(RecordingMovement, FloatingPawnMovement, 0x2b5e8d14c07af963ull,
                      0x6f0c93e7d42a1b58ull)

public:
    explicit RecordingMovement(Allocator& allocator) noexcept : FloatingPawnMovement(allocator) {
        SetTickBeforeOwner(nextBeforeOwner);
    }

    void OnTick(const TickContext& context) noexcept override {
        Record(secondTag ? "b.move" : "a.move");
        FloatingPawnMovement::OnTick(context);
    }

    static inline bool nextBeforeOwner = true;
    bool secondTag = false;
};

// 상자 root·Recording 이동·hook 세는 컴포넌트를 가진 Pawn이다. OnTick을 남긴다.
class BoxPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(BoxPawn, Pawn, 0x93a17c0e5f2b48d6ull, 0x0e6d4b2f81c7a395ull)

public:
    static inline const Vec3d RootExtent = Vec3d(30.0, 40.0, 50.0);

    explicit BoxPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
        PrimaryTick().tick = true;
    }

    Result<void> OnAwake() noexcept override {
        World& world = GetWorld();
        auto root = world.AddComponent<BoxComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        auto sized = world.With<BoxComponent>(
            root.Value(), [](BoxComponent& box) noexcept { return box.SetBoxExtent(RootExtent); });
        if (!sized) {
            return sized;
        }

        if (auto set = SetRootComponent(root.Value()); !set) {
            return set;
        }

        auto agent = world.AddComponent<CountingPathAgent>(Handle());
        if (!agent) {
            return Result<void>::Failure(agent.Error());
        }

        agentHandle = agent.Value();
        if (!nextWithMovement) {
            return Result<void>::Success();
        }

        auto movement = world.AddComponent<RecordingMovement>(Handle());
        return movement ? Result<void>::Success() : Result<void>::Failure(movement.Error());
    }

    void OnTick(const TickContext&) noexcept override {
        Record(secondTag ? "b.pawn" : "a.pawn");
    }

    static inline bool nextWithMovement = true;
    ObjectHandle agentHandle;
    bool secondTag = false;
};

// Tick을 남기는 AI Controller다(AiController는 Tick한다 — OnControllerTick hook).
class TickingAi final : public AiController {
    ROCKS_NATIVE_TYPE(TickingAi, AiController, 0x5c09e4b7a18d3f62ull, 0xd2a6f15e0b8c7349ull)

public:
    explicit TickingAi(Allocator& allocator) noexcept : AiController(allocator) {
    }

protected:
    void OnControllerTick(const TickContext&) noexcept override {
        Record("ai");
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<CountingPathAgent>(types);
    if (registered) {
        registered = RegisterOne<RecordingMovement>(types);
    }

    if (registered) {
        registered = RegisterOne<BoxPawn>(types);
    }

    if (registered) {
        registered = RegisterOne<TickingAi>(types);
    }

    return registered;
}

struct Fixture {
    explicit Fixture(bool withPhysics) noexcept {
        RecordingMovement::nextBeforeOwner = true;
        BoxPawn::nextWithMovement = true;
        ResetEvents();
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        if (withPhysics) {
            subsystems[0] = PhysicsWorldSubsystem::Type();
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
        RecordingMovement::nextBeforeOwner = true;
        BoxPawn::nextWithMovement = true;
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

    // 윗면 z 0인 넓은 정적 바닥이다.
    bool Floor() noexcept {
        World& world = Current();
        auto actor = world.SpawnActorDeferred<Actor>();
        if (!actor) {
            return false;
        }

        auto box = world.AddComponent<BoxComponent>(actor.Value());
        if (!box) {
            return false;
        }

        (void)world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
            (void)value.SetBoxExtent(Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness));
            (void)value.SetRelativeLocation(Vec3d(0.0, 0.0, -FloorHalfThickness));
        });
        return world.FinishSpawning(actor.Value()).IsOk();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

ObjectHandle SpawnCharacterAt(World& world, const Vec3d& at,
                              const Vec3d& scale = Vec3d::One()) noexcept {
    auto spawned =
        world.SpawnActor<Character>(SpawnParams::At(Transform(Quatd::Identity(), at, scale)));
    return spawned ? spawned.Value() : ObjectHandle{};
}

ObjectHandle MovementOfCharacter(World& world, ObjectHandle character) noexcept {
    auto movement = world.With<Character>(
        character, [](Character& value) noexcept { return value.CharacterMovementHandle(); });
    return movement ? movement.Value() : ObjectHandle{};
}

ObjectHandle MovementOfPawn(World& world, ObjectHandle pawn) noexcept {
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    return movement ? movement.Value() : ObjectHandle{};
}

ObjectHandle AgentOf(World& world, ObjectHandle pawn) noexcept {
    auto agent =
        world.With<BoxPawn>(pawn, [](BoxPawn& value) noexcept { return value.agentHandle; });
    return agent ? agent.Value() : ObjectHandle{};
}

ObjectHandle SpawnBoxPawn(World& world, const Vec3d& at = Vec3d()) noexcept {
    auto spawned =
        world.SpawnActor<BoxPawn>(SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    return spawned ? spawned.Value() : ObjectHandle{};
}

template <class Call>
bool WithNavMovement(World& world, ObjectHandle movement, Call&& call) noexcept {
    return world
        .With<NavMovementComponent>(movement,
                                    [&](NavMovementComponent& value) noexcept { call(value); })
        .IsOk();
}

AgentCounts CountsOf(World& world, ObjectHandle agent) noexcept {
    auto counts = world.With<CountingPathAgent>(
        agent, [](CountingPathAgent& value) noexcept { return value.counts; });
    return counts ? counts.Value() : AgentCounts{};
}

bool Possess(World& world, ObjectHandle controller, ObjectHandle pawn) noexcept {
    return world
        .With<Controller>(controller,
                          [&](Controller& value) noexcept { return value.Possess(pawn); })
        .IsOk();
}

} // namespace

// 39.2절: 발 위치는 대상 위치 − bounds Z 반 크기(Floating), 캐릭터는 capsule 반 높이 × 중력
// 방향이다. 대상이 없으면 비었다. 캐릭터 nav agent 위치는 발 위치다.
TEST(PathFollowingAgent_FeetLocation) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d at(100.0, 200.0, 300.0);
    const ObjectHandle pawn = SpawnBoxPawn(world, at);
    REQUIRE(!pawn.IsNull());
    const ObjectHandle floating = MovementOfPawn(world, pawn);
    REQUIRE(!floating.IsNull());
    CHECK(WithNavMovement(world, floating, [&](NavMovementComponent& value) noexcept {
        const Optional<Vec3d> feet = value.FeetLocation();
        REQUIRE(feet.HasValue());
        CHECK(NearVector(feet.Value(), at - Vec3d(0.0, 0.0, BoxPawn::RootExtent.z)));
        REQUIRE(value.SetUpdatedComponent({}));
        CHECK(!value.FeetLocation().HasValue());
    }));

    const ObjectHandle character = SpawnCharacterAt(world, at);
    REQUIRE(!character.IsNull());
    const ObjectHandle movement = MovementOfCharacter(world, character);
    const Vec3d down = at - Vec3d(0.0, 0.0, Character::DefaultCapsuleHalfHeight);
    CHECK(WithNavMovement(world, movement, [&](NavMovementComponent& value) noexcept {
        const Optional<Vec3d> feet = value.FeetLocation();
        REQUIRE(feet.HasValue());
        CHECK(NearVector(feet.Value(), down));
    }));
    CHECK(world.With<Character>(character, [&](Character& value) noexcept {
        CHECK(NearVector(value.NavAgentLocation(), down));
    }));

    // 옆 중력(+X)이면 발은 +X 쪽이다.
    CHECK(world.With<CharacterMovementComponent>(
        movement, [](CharacterMovementComponent& value) noexcept {
            CHECK(value.SetGravityDirection(Vec3d(1.0, 0.0, 0.0)));
        }));
    CHECK(world.With<Character>(character, [&](Character& value) noexcept {
        CHECK(NearVector(value.NavAgentLocation(),
                         at + Vec3d(Character::DefaultCapsuleHalfHeight, 0.0, 0.0)));
    }));
}

// 39.2절: 충돌 원기둥 — capsule(scale·끝 반구), 상자(√(x² + y²)·z), 뿌리 충돌이 꺼지면 충돌이
// 켜진 Primitive 전체의 최댓값, 아무것도 없으면 0.
TEST(PathFollowingAgent_CollisionCylinder) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d scale(2.0, 1.0, 3.0);
    const ObjectHandle character = SpawnCharacterAt(world, Vec3d(), scale);
    REQUIRE(!character.IsNull());
    // 반지름 34 × max(2, 1) = 68, 끝 반구 중심 (88 − 34) × 3 = 162.
    const double scaledRadius = Character::DefaultCapsuleRadius * scale.x;
    const double endCap =
        (Character::DefaultCapsuleHalfHeight - Character::DefaultCapsuleRadius) * scale.z;
    CHECK(world.With<Actor>(character, [&](Actor& value) noexcept {
        double radius = 0.0;
        double halfHeight = 0.0;
        value.SimpleCollisionCylinder(radius, halfHeight);
        CHECK(Near(radius, scaledRadius));
        CHECK(Near(halfHeight, scaledRadius + endCap));
    }));

    const ObjectHandle pawn = SpawnBoxPawn(world);
    REQUIRE(!pawn.IsNull());
    const Vec3d extent = BoxPawn::RootExtent;
    CHECK(world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        double radius = 0.0;
        double halfHeight = 0.0;
        value.SimpleCollisionCylinder(radius, halfHeight);
        CHECK(Near(radius, math::Sqrt(extent.x * extent.x + extent.y * extent.y)));
        CHECK(Near(halfHeight, extent.z));
        // 목표 Pawn 판정은 offset 0과 같은 원기둥이다.
        Vec3d offset(1.0, 1.0, 1.0);
        double goalRadius = 0.0;
        double goalHalfHeight = 0.0;
        value.MoveGoalReachTest(character, Vec3d(5.0, 0.0, 0.0), offset, goalRadius,
                                goalHalfHeight);
        CHECK(NearVector(offset, Vec3d()));
        CHECK(Near(goalRadius, radius) && Near(goalHalfHeight, halfHeight));
        CHECK(NearVector(value.MoveGoalOffset(character), Vec3d()));
    }));

    // 뿌리 충돌을 끄고 더 큰 상자를 더하면 그 상자(충돌 켬)만 센다.
    const Vec3d tall(10.0, 10.0, 70.0);
    auto extra = world.AddComponent<BoxComponent>(pawn);
    REQUIRE(extra);
    CHECK(world.With<BoxComponent>(
        extra.Value(), [&](BoxComponent& value) noexcept { CHECK(value.SetBoxExtent(tall)); }));
    auto root =
        world.With<Actor>(pawn, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    CHECK(world.With<BoxComponent>(root.Value(), [](BoxComponent& value) noexcept {
        CHECK(value.SetCollisionEnabled(CollisionEnabled::NoCollision));
    }));
    CHECK(world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        double radius = 0.0;
        double halfHeight = 0.0;
        value.SimpleCollisionCylinder(radius, halfHeight);
        CHECK(Near(radius, math::Sqrt(tall.x * tall.x + tall.y * tall.y)));
        CHECK(Near(halfHeight, tall.z));
    }));

    // 충돌이 켜진 Primitive가 없으면 0이다.
    CHECK(world.With<BoxComponent>(extra.Value(), [](BoxComponent& value) noexcept {
        CHECK(value.SetCollisionEnabled(CollisionEnabled::NoCollision));
    }));
    CHECK(world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        double radius = 1.0;
        double halfHeight = 1.0;
        value.SimpleCollisionCylinder(radius, halfHeight);
        CHECK(radius == 0.0 && halfHeight == 0.0);
    }));
}

// 39.2절: updateNavAgentWithOwnersCollision이 켜져 있으면 agent 반경·높이는 capsule(반 높이 × 2)·
// 그 밖은 충돌 원기둥에서, 꺼져 있으면 저장 값이다. 저장 값은 유한하고 0 이상이거나 −1이다.
TEST(PathFollowingAgent_AgentSizeFromCollision) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle character = SpawnCharacterAt(world, Vec3d());
    REQUIRE(!character.IsNull());
    const ObjectHandle movement = MovementOfCharacter(world, character);
    CHECK(WithNavMovement(world, movement, [](NavMovementComponent& value) noexcept {
        const NavAgentProperties fromCapsule = value.NavAgentPropertiesForPaths();
        CHECK(Near(fromCapsule.radius, Character::DefaultCapsuleRadius));
        CHECK(Near(fromCapsule.height, Character::DefaultCapsuleHalfHeight * 2.0));

        NavAgentProperties stored;
        stored.radius = 50.0f;
        stored.height = 120.0f;
        CHECK(value.SetNavAgentProperties(stored));
        // 켜져 있으면 저장 값 대신 capsule이다.
        CHECK(Near(value.NavAgentPropertiesForPaths().radius, Character::DefaultCapsuleRadius));
        NavMovementProperties properties = value.GetNavMovementProperties();
        properties.updateNavAgentWithOwnersCollision = false;
        CHECK(value.SetNavMovementProperties(properties));
        const NavAgentProperties kept = value.NavAgentPropertiesForPaths();
        CHECK(kept.radius == 50.0f && kept.height == 120.0f);

        NavAgentProperties bad = stored;
        bad.radius = -2.0f;
        CHECK(value.SetNavAgentProperties(bad).Error() == ErrorCode::InvalidArgument);
        bad.radius = NAN;
        CHECK(value.SetNavAgentProperties(bad).Error() == ErrorCode::InvalidArgument);
        CHECK(value.StoredNavAgentProperties().radius == 50.0f);
        NavAgentProperties unknown;
        CHECK(value.SetNavAgentProperties(unknown));
        CHECK(value.StoredNavAgentProperties().radius == NavAgentProperties::UnknownSize);
    }));

    // capsule이 아닌 뿌리는 충돌 원기둥이다.
    const ObjectHandle pawn = SpawnBoxPawn(world);
    REQUIRE(!pawn.IsNull());
    const Vec3d extent = BoxPawn::RootExtent;
    CHECK(WithNavMovement(
        world, MovementOfPawn(world, pawn), [&](NavMovementComponent& value) noexcept {
            const NavAgentProperties fromBox = value.NavAgentPropertiesForPaths();
            CHECK(Near(fromBox.radius, math::Sqrt(extent.x * extent.x + extent.y * extent.y)));
            CHECK(Near(fromBox.height, extent.z * 2.0));
        }));
}

// 39.2절: 제동 거리 — 기반은 maxSpeed, 고정 거리는 1e-4 초과일 때만 켠다. 캐릭터는 v² / (2 ×
// 감속), 감속이 0이면 maxSpeed다.
TEST(PathFollowingAgent_BrakingDistance) {
    constexpr double MaxSpeed = 600.0;
    constexpr double Deceleration = 1000.0;
    constexpr float FixedDistance = 250.0f;
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle pawn = SpawnBoxPawn(world);
    REQUIRE(!pawn.IsNull());
    CHECK(WithNavMovement(
        world, MovementOfPawn(world, pawn), [](NavMovementComponent& value) noexcept {
            CHECK(Near(value.PathFollowingBrakingDistance(MaxSpeed), MaxSpeed));
            value.SetFixedBrakingDistance(1.0e-5f);
            CHECK(!value.GetNavMovementProperties().useFixedBrakingDistanceForPaths);
            value.SetFixedBrakingDistance(FixedDistance);
            CHECK(value.GetNavMovementProperties().useFixedBrakingDistanceForPaths);
            CHECK(Near(value.PathFollowingBrakingDistance(MaxSpeed), FixedDistance));
            CHECK(Near(value.MaxSpeedForNavMovement(), value.MaxSpeed()));
        }));

    const ObjectHandle character = SpawnCharacterAt(world, Vec3d());
    REQUIRE(!character.IsNull());
    const ObjectHandle movement = MovementOfCharacter(world, character);
    CHECK(world.With<CharacterMovementComponent>(
        movement, [](CharacterMovementComponent& value) noexcept {
            value.SetMovementMode(MovementMode::Flying);
            // 날기 기본 감속은 0이다 — 멈출 수 없으니 maxSpeed.
            CHECK(Near(value.PathFollowingBrakingDistance(MaxSpeed), MaxSpeed));
            CharacterMovementSettings settings = value.Settings();
            settings.brakingDecelerationFlying = Deceleration;
            CHECK(value.SetSettings(settings));
            CHECK(Near(value.PathFollowingBrakingDistance(MaxSpeed),
                       MaxSpeed * MaxSpeed / (2.0 * Deceleration)));
            value.SetFixedBrakingDistance(FixedDistance);
            CHECK(Near(value.PathFollowingBrakingDistance(MaxSpeed), FixedDistance));
            CHECK(value.CanStopPathFollowing());
            value.SetMovementMode(MovementMode::Falling);
            CHECK(!value.CanStopPathFollowing());
        }));
}

// 39.2절: StopMovementImmediately는 속도를 0으로 하고 경로 추종에 OnUnableToMove(이동)를 알린다.
// StopMovementKeepPathing은 알리지 않고 stopMovementAbortPaths를 되돌린다. 그 표지가 꺼져 있으면
// 알리지 않는다.
TEST(PathFollowingAgent_StopMovementNotifiesAgent) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle pawn = SpawnBoxPawn(world);
    REQUIRE(!pawn.IsNull());
    const ObjectHandle movement = MovementOfPawn(world, pawn);
    const ObjectHandle agent = AgentOf(world, pawn);
    REQUIRE(!movement.IsNull() && !agent.IsNull());
    CHECK(WithNavMovement(world, movement, [&](NavMovementComponent& value) noexcept {
        // 경로 추종이 없으면 아무에게도 알리지 않는다.
        CHECK(value.PathFollowingAgent().IsNull());
        value.StopMovementImmediately();
        value.SetPathFollowingAgent(agent);
        CHECK(value.PathFollowingAgent() == agent);
        CHECK(value.SetVelocity(Vec3d(100.0, 0.0, 0.0)));
        value.StopMovementImmediately();
        CHECK(NearVector(value.Velocity(), Vec3d()));
    }));
    AgentCounts counts = CountsOf(world, agent);
    CHECK(counts.unableToMove == 1);
    CHECK(counts.lastInstigator == movement);

    CHECK(WithNavMovement(world, movement, [](NavMovementComponent& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(100.0, 0.0, 0.0)));
        value.StopMovementKeepPathing();
        CHECK(NearVector(value.Velocity(), Vec3d()));
        CHECK(value.GetNavMovementProperties().stopMovementAbortPaths);
        NavMovementProperties properties = value.GetNavMovementProperties();
        properties.stopMovementAbortPaths = false;
        CHECK(value.SetNavMovementProperties(properties));
        value.StopMovementImmediately();
    }));
    counts = CountsOf(world, agent);
    CHECK(counts.unableToMove == 1);
}

// 39.2절: 캐릭터가 떨어지기 시작하면 OnStartedFalling, 착지 처리 끝에 OnLanded를 한 번씩 알린다.
// 웅크리면 눈 높이는 crouchedHalfHeight × 0.8이고 nav agent 위치는 웅크린 발 위치다.
TEST(PathFollowingAgent_FallingLandingAndEyeHeight) {
    constexpr double DropHeight = 100.0;
    constexpr double CrouchedHalfHeight = 50.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(fixture.Floor());
    const ObjectHandle character =
        SpawnCharacterAt(world, Vec3d(0.0, 0.0, StandHeight + DropHeight));
    REQUIRE(!character.IsNull());
    const ObjectHandle movement = MovementOfCharacter(world, character);
    auto agent = world.AddComponent<CountingPathAgent>(character);
    REQUIRE(agent);
    CHECK(WithNavMovement(world, movement, [&](NavMovementComponent& value) noexcept {
        value.SetPathFollowingAgent(agent.Value());
    }));
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    REQUIRE(Possess(world, ai.Value(), character));
    // Possess의 Restart가 이동을 멈춘다(StopMovementImmediately → OnUnableToMove). 그 뒤 AI
    // Controller의 경로 추종이 이동에 연결되므로 대역을 다시 건다.
    CHECK(WithNavMovement(world, movement, [&](NavMovementComponent& value) noexcept {
        value.SetPathFollowingAgent(agent.Value());
    }));
    AgentCounts counts = CountsOf(world, agent.Value());
    CHECK(counts.unableToMove == 1);
    CHECK(counts.landed == 0);

    bool walking = false;
    for (int frame = 0; frame < MaxLandingFrames && !walking; ++frame) {
        fixture.Frames(1);
        auto mode = world.With<CharacterMovementComponent>(
            movement,
            [](CharacterMovementComponent& value) noexcept { return value.GetMovementMode(); });
        walking = mode && mode.Value() == MovementMode::Walking;
    }

    REQUIRE(walking);
    fixture.Frames(2);
    counts = CountsOf(world, agent.Value());
    CHECK(counts.startedFalling == 1);
    CHECK(counts.landed == 1);

    // 서 있으면 baseEyeHeight(64)다. 웅크린 반 높이를 바꾸면 웅크린 눈 높이가 따라간다.
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(Near(value.EyeHeight(), Pawn::DefaultBaseEyeHeight));
        CHECK(Near(value.CrouchedEyeHeight(), CharacterMovementSettings().crouchedHalfHeight *
                                                  Character::CrouchedEyeHeightRatio));
    }));
    CHECK(world.With<CharacterMovementComponent>(
        movement, [](CharacterMovementComponent& value) noexcept {
            CharacterMovementSettings settings = value.Settings();
            settings.canCrouch = true;
            settings.crouchedHalfHeight = CrouchedHalfHeight;
            CHECK(value.SetSettings(settings));
        }));
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.Crouch(); }));
    fixture.Frames(1);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        REQUIRE(value.IsCrouched());
        const double eye = CrouchedHalfHeight * Character::CrouchedEyeHeightRatio;
        CHECK(Near(value.EyeHeight(), eye));
        const Vec3d at = value.ActorLocation();
        CHECK(NearVector(value.PawnViewLocation(), at + Vec3d(0.0, 0.0, eye)));
        CHECK(NearVector(value.NavAgentLocation(), at - Vec3d(0.0, 0.0, CrouchedHalfHeight)));
    }));
}

// 39.2절: Pawn 눈 높이·view·nav agent 위치(Actor 위치 ± 눈 높이). 비유한 눈 높이는 거절한다.
TEST(PathFollowingAgent_PawnEyeAndAgentLocation) {
    constexpr float EyeHeight = 90.0f;
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d at(10.0, 20.0, 100.0);
    const ObjectHandle pawn = SpawnBoxPawn(world, at);
    REQUIRE(!pawn.IsNull());
    CHECK(world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        CHECK(value.BaseEyeHeight() == Pawn::DefaultBaseEyeHeight);
        CHECK(NearVector(value.ActorLocation(), at));
        CHECK(
            NearVector(value.PawnViewLocation(), at + Vec3d(0.0, 0.0, Pawn::DefaultBaseEyeHeight)));
        CHECK(
            NearVector(value.NavAgentLocation(), at - Vec3d(0.0, 0.0, Pawn::DefaultBaseEyeHeight)));
        CHECK(value.SetBaseEyeHeight(NAN).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetBaseEyeHeight(EyeHeight));
        CHECK(Near(value.EyeHeight(), EyeHeight));
        CHECK(NearVector(value.PawnViewLocation(), at + Vec3d(0.0, 0.0, EyeHeight)));
    }));
}

// 39.2절 ERD127: 이동 컴포넌트 OnTick은 Controller OnTick 뒤다(우선순위가 더 앞이어도). 이동이
// 소유보다 먼저 Tick하면 Pawn 간선은 걸지 않는다(Pawn은 이미 이동 뒤). 아니면 Pawn 간선도 건다.
// 이동 컴포넌트가 없으면 Pawn 간선만이다. Pawn을 바꾸면 옛 간선을 뗀다.
TEST(PathFollowingAgent_MovementTicksAfterController) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<TickingAi>();
    REQUIRE(ai);
    const ObjectHandle controller = ai.Value();

    // 이동이 소유보다 먼저(기본): ai → 이동 → Pawn, Pawn 간선은 없다.
    const ObjectHandle first = SpawnBoxPawn(world);
    REQUIRE(!first.IsNull());
    const ObjectHandle firstMovement = MovementOfPawn(world, first);
    REQUIRE(world.SetTickPriority(first, EarlyPriority));
    REQUIRE(world.SetTickPriority(firstMovement, EarlyPriority));
    REQUIRE(Possess(world, controller, first));
    fixture.Frames(1);
    ResetEvents();
    fixture.Frames(1);
    const char* const ordered[] = {"ai", "a.move", "a.pawn"};
    CHECK(EventsAre(ordered));

    // 이동이 소유 뒤일 수 있으면 Pawn 간선도 건다: ai → Pawn → 이동(Pawn 우선순위가 더 앞).
    RecordingMovement::nextBeforeOwner = false;
    const ObjectHandle second = SpawnBoxPawn(world);
    REQUIRE(!second.IsNull());
    const ObjectHandle secondMovement = MovementOfPawn(world, second);
    CHECK(world.With<BoxPawn>(second, [](BoxPawn& value) noexcept { value.secondTag = true; }));
    CHECK(world.With<RecordingMovement>(
        secondMovement, [](RecordingMovement& value) noexcept { value.secondTag = true; }));
    REQUIRE(world.SetTickPriority(second, EarlyPriority));
    REQUIRE(world.SetTickPriority(secondMovement, LessEarlyPriority));
    REQUIRE(Possess(world, controller, second));
    fixture.Frames(1);
    ResetEvents();
    fixture.Frames(1);
    // 옛 Pawn은 간선이 풀려 우선순위대로 먼저 돈다.
    const char* const moved[] = {"a.move", "a.pawn", "ai", "b.pawn", "b.move"};
    CHECK(EventsAre(moved));
    // 간선 확인: 새 Pawn의 두 간선은 있고, 옛 Pawn 쪽은 없다.
    CHECK(world
              .RemoveTickPrerequisite(TickPoint{first}, TickPoint{controller},
                                      TickEdgeSource::Framework)
              .Error() == ErrorCode::NotFound);
    CHECK(world
              .RemoveTickPrerequisite(TickPoint{firstMovement}, TickPoint{controller},
                                      TickEdgeSource::Framework)
              .Error() == ErrorCode::NotFound);
    CHECK(world.RemoveTickPrerequisite(TickPoint{second}, TickPoint{controller},
                                       TickEdgeSource::Framework));
    CHECK(world.RemoveTickPrerequisite(TickPoint{secondMovement}, TickPoint{controller},
                                       TickEdgeSource::Framework));

    // 이동 컴포넌트 없는 Pawn은 Pawn 간선만이다.
    BoxPawn::nextWithMovement = false;
    const ObjectHandle bare = SpawnBoxPawn(world);
    REQUIRE(!bare.IsNull());
    REQUIRE(MovementOfPawn(world, bare).IsNull());
    REQUIRE(Possess(world, controller, bare));
    CHECK(world.RemoveTickPrerequisite(TickPoint{bare}, TickPoint{controller},
                                       TickEdgeSource::Framework));
}

} // namespace gameplay_path_following_agent_tests_file
