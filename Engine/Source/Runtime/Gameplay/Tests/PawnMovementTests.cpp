#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// Pawn 이동 입력·Controller 이동 입력 무시·Pawn 이동 컴포넌트 시험이다(Docs/Design/EngineRuntime
// 34.6·34.7절, CM12c). 물리 장면이 없는 World라 대상은 sweep 없이 움직인다(충돌 미끄러짐은 Physics
// 모듈 MovementCollision_ 시험).
using namespace rocks;
namespace gameplay_pawn_movement_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
// 한 프레임 가속(4000 × 1/60)·감속(8000 × 1/60)이다.
constexpr double OneFrameAcceleration = FloatingPawnMovement::DefaultAcceleration * FrameSeconds;
constexpr double OneFrameDeceleration = FloatingPawnMovement::DefaultDeceleration * FrameSeconds;
// 최대 속도에 닿을 만큼의 프레임(1200 / 66.7 = 18)보다 넉넉하다.
constexpr int SaturateFrames = 30;
constexpr double OverSpeed = 2000.0;
constexpr double HalfTimeScale = 0.5;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

// root SceneComponent와 Floating(또는 Spectator) 이동을 가진 Pawn이다.
class MovingPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(MovingPawn, Pawn, 0x7c41d9e2a05b3f68ull, 0x3e8b5a1f09c7d264ull)

public:
    explicit MovingPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        if (auto set = SetRootComponent(root.Value()); !set) {
            return set;
        }

        auto movement = spectator ? GetWorld().AddComponent<SpectatorPawnMovement>(Handle())
                                  : GetWorld().AddComponent<FloatingPawnMovement>(Handle());
        return movement ? Result<void>::Success() : Result<void>::Failure(movement.Error());
    }

    static inline bool spectator = false;
};

// 경로를 따르는 중인 AI Controller다(IsFollowingAPath 참 — 내비게이션 CR30 전 대역).
class PathAi final : public AiController {
    ROCKS_NATIVE_TYPE(PathAi, AiController, 0x5a3c81f7d2e46b09ull, 0xe92d074b6c1a3f58ull)

public:
    explicit PathAi(Allocator& allocator) noexcept : AiController(allocator) {
    }

    bool IsFollowingAPath() const noexcept override {
        return true;
    }
};

class MovingDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(MovingDirector, GameDirector, 0x19f4c7b2e6083a5dull, 0xb05e2d7c4a91f386ull)

public:
    explicit MovingDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        defaultPawnType = ObjectTypeIdOf<MovingPawn>();
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<MovingPawn>(types);
    if (registered) {
        registered = RegisterOne<MovingDirector>(types);
    }

    if (registered) {
        registered = RegisterOne<PathAi>(types);
    }

    return registered;
}

struct Fixture {
    Fixture() noexcept {
        MovingPawn::spectator = false;
        game.defaultDirectorType = ObjectTypeIdOf<MovingDirector>();
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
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
        MovingPawn::spectator = false;
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    ObjectHandle PlayerController() noexcept {
        auto player = client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
        auto controller = client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(player.Value(), [](LocalPlayer& local) noexcept {
                return local.PlayerControllerHandle();
            });
        });
        return controller ? controller.Value() : ObjectHandle{};
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(engine->RunFrame());
        }
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

ObjectHandle MovementOf(World& world, ObjectHandle pawn) noexcept {
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    return movement ? movement.Value() : ObjectHandle{};
}

Vec3d VelocityOf(World& world, ObjectHandle movement) noexcept {
    auto velocity = world.With<MovementComponent>(
        movement, [](MovementComponent& value) noexcept { return value.Velocity(); });
    return velocity ? velocity.Value() : Vec3d();
}

Vec3d LocationOf(World& world, ObjectHandle pawn) noexcept {
    auto location = world.With<Actor>(pawn, [&](Actor& actor) noexcept {
        auto inner =
            world.With<SceneComponent>(actor.RootComponent(), [](SceneComponent& scene) noexcept {
                return scene.WorldLocation();
            });
        return inner ? inner.Value() : Vec3d();
    });
    return location ? location.Value() : Vec3d();
}

void Push(World& world, ObjectHandle pawn, const Vec3d& direction, double scale = 1.0) noexcept {
    CHECK(world.With<Pawn>(
        pawn, [&](Pawn& value) noexcept { value.AddMovementInput(direction, scale); }));
}

// AI Controller(AiT)가 조종하는 이동 Pawn이다.
template <class AiT = AiController>
bool SpawnPossessed(World& world, ObjectHandle& pawn, ObjectHandle& controller) noexcept {
    auto spawned = world.SpawnActor<MovingPawn>();
    auto ai = world.SpawnActor<AiT>();
    if (!spawned || !ai) {
        return false;
    }

    pawn = spawned.Value();
    controller = ai.Value();
    return world
        .With<Controller>(controller,
                          [&](Controller& value) noexcept { return value.Possess(pawn); })
        .IsOk();
}

} // namespace

// 34.6절: 이동 컴포넌트가 없는 Pawn은 입력을 직접 쌓고 소비한다. Controller의 무시 수는 세고,
// force는 무시를 넘는다. 비유한 입력은 버린다.
TEST(PawnMovement_PawnInputAccumulatesAndIgnores) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto plain = world.SpawnActor<Pawn>();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(plain && ai);
    const ObjectHandle pawn = plain.Value();
    CHECK(world.With<Pawn>(pawn, [](Pawn& value) noexcept {
        CHECK(value.MovementComponentHandle().IsNull());
        value.AddMovementInput(Vec3d(1.0, 0.0, 0.0), 0.5);
        value.AddMovementInput(Vec3d(1.0, 0.0, 0.0), 0.5);
        value.AddMovementInput(Vec3d(NAN, 0.0, 0.0));
        CHECK(NearVector(value.PendingMovementInputVector(), Vec3d(1.0, 0.0, 0.0)));
        CHECK(NearVector(value.ConsumeMovementInputVector(), Vec3d(1.0, 0.0, 0.0)));
        CHECK(NearVector(value.PendingMovementInputVector(), Vec3d()));
        CHECK(NearVector(value.LastMovementInputVector(), Vec3d(1.0, 0.0, 0.0)));
        CHECK(!value.IsMoveInputIgnored());
    }));
    CHECK(world.With<Controller>(ai.Value(), [&](Controller& value) noexcept {
        CHECK(!value.IsPlayerController() && value.IsLocalController());
        CHECK(!value.IsLocalPlayerController() && !value.IsFollowingAPath());
        value.SetIgnoreMoveInput(true);
        value.SetIgnoreMoveInput(true);
        value.SetIgnoreMoveInput(false);
        CHECK(value.IsMoveInputIgnored());
        return value.Possess(pawn);
    }));
    CHECK(world.With<Pawn>(pawn, [](Pawn& value) noexcept {
        CHECK(value.IsMoveInputIgnored());
        value.AddMovementInput(Vec3d(0.0, 1.0, 0.0));
        CHECK(NearVector(value.PendingMovementInputVector(), Vec3d()));
        value.AddMovementInput(Vec3d(0.0, 1.0, 0.0), 1.0, true);
        CHECK(NearVector(value.PendingMovementInputVector(), Vec3d(0.0, 1.0, 0.0)));
    }));
    CHECK(world.With<Controller>(ai.Value(), [](Controller& value) noexcept {
        value.SetIgnoreMoveInput(false);
        value.SetIgnoreMoveInput(false);
        CHECK(!value.IsMoveInputIgnored());
        value.SetIgnoreMoveInput(true);
        value.ResetIgnoreMoveInput();
        CHECK(!value.IsMoveInputIgnored());
        // 255에서 멈춘다: 300번 세고 255번 풀면 0이다.
        constexpr int Overflow = 300;
        constexpr int Saturated = 255;
        for (int index = 0; index < Overflow; ++index) {
            value.SetIgnoreMoveInput(true);
        }

        for (int index = 0; index < Saturated; ++index) {
            value.SetIgnoreMoveInput(false);
        }

        CHECK(!value.IsMoveInputIgnored());
    }));
}

// 34.7절: Pawn 입력은 이동 컴포넌트로 가고(UE GetMovementComponent), 컴포넌트는 소유
// Pawn·Controller를 안다. Pawn이 아닌 소유의 대상은 TypeMismatch다(ERD87).
TEST(PawnMovement_ComponentDelegatesToPawn) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle pawn;
    ObjectHandle controller;
    REQUIRE(SpawnPossessed(world, pawn, controller));
    const ObjectHandle movement = MovementOf(world, pawn);
    REQUIRE(!movement.IsNull());
    Push(world, pawn, Vec3d(0.0, 1.0, 0.0), 0.25);
    CHECK(world.With<FloatingPawnMovement>(movement, [&](FloatingPawnMovement& value) noexcept {
        CHECK(value.PawnOwner() == pawn);
        CHECK(value.ControllerHandle() == controller);
        CHECK(!value.IsMoveInputIgnored());
        CHECK(NearVector(value.PendingInputVector(), Vec3d(0.0, 0.25, 0.0)));
        // 비유한 입력은 컴포넌트 경로에서도 버린다.
        value.AddInputVector(Vec3d(NAN, 0.0, 0.0));
        CHECK(NearVector(value.PendingInputVector(), Vec3d(0.0, 0.25, 0.0)));
        value.RequestPathMove(Vec3d(0.0, 0.25, 0.0));
        CHECK(NearVector(value.ConsumeInputVector(), Vec3d(0.0, 0.5, 0.0)));
        CHECK(NearVector(value.LastInputVector(), Vec3d(0.0, 0.5, 0.0)));
        value.RequestDirectMove(Vec3d(10.0, 0.0, 0.0), false);
        CHECK(NearVector(value.Velocity(), Vec3d(10.0, 0.0, 0.0)));
        CHECK(!value.IsFalling() && value.CanStopPathFollowing());
        NavMovementProperties properties = value.GetNavMovementProperties();
        CHECK(properties.stopMovementAbortPaths && !properties.useAccelerationForPaths);
        properties.useFixedBrakingDistanceForPaths = true;
        properties.fixedPathBrakingDistance = 50.0f;
        CHECK(value.SetNavMovementProperties(properties));
        value.ClearFixedBrakingDistance();
        CHECK(!value.GetNavMovementProperties().useFixedBrakingDistanceForPaths);
        properties.fixedPathBrakingDistance = -1.0f;
        CHECK(!value.SetNavMovementProperties(properties));
    }));

    // Controller 소유의 대상은 받지 않는다.
    auto scene = world.AddComponent<SceneComponent>(controller);
    auto stray = world.AddComponent<FloatingPawnMovement>(controller);
    REQUIRE(scene && stray);
    CHECK(
        world.With<FloatingPawnMovement>(stray.Value(), [&](FloatingPawnMovement& value) noexcept {
            auto set = value.SetUpdatedComponent(scene.Value());
            CHECK(!set && set.Error() == ErrorCode::TypeMismatch);
            CHECK(value.UpdatedComponent().IsNull() && value.PawnOwner().IsNull());
            CHECK(value.IsMoveInputIgnored());
        }));
}

// 34.7절: Floating 이동은 입력으로 가속하고(최대 속도 1200), 입력이 없으면 감속하며, 방향 전환은
// turningBoost로 속도 크기를 늘리지 않고 돌린다. 아날로그 입력은 최대 속도를 줄인다.
TEST(PawnMovement_FloatingAcceleratesAndBrakes) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle pawn;
    ObjectHandle controller;
    REQUIRE(SpawnPossessed(world, pawn, controller));
    const ObjectHandle movement = MovementOf(world, pawn);
    REQUIRE(!movement.IsNull());
    const Vec3d start = LocationOf(world, pawn);
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(OneFrameAcceleration, 0.0, 0.0), 1.0e-4));
    CHECK(Near(LocationOf(world, pawn).x - start.x, OneFrameAcceleration * FrameSeconds, 1.0e-4));
    for (int frame = 0; frame < SaturateFrames; ++frame) {
        Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(1);
    }

    const double maxSpeed = FloatingPawnMovement::DefaultMaxSpeed;
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(maxSpeed, 0.0, 0.0), 1.0e-4));

    // 옆 입력: 방향을 turningBoost × dt만큼 돌리고 가속을 더한다(크기는 최대 아래).
    Push(world, pawn, Vec3d(0.0, 1.0, 0.0));
    fixture.Frames(1);
    const double turn = FloatingPawnMovement::DefaultTurningBoost * FrameSeconds;
    const Vec3d turned(maxSpeed - maxSpeed * turn, maxSpeed * turn + OneFrameAcceleration, 0.0);
    CHECK(NearVector(VelocityOf(world, movement), turned, 1.0e-4));

    // 입력이 없으면 감속한다.
    CHECK(world.With<FloatingPawnMovement>(movement, [&](FloatingPawnMovement& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(maxSpeed, 0.0, 0.0)));
    }));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(maxSpeed - OneFrameDeceleration, 0.0, 0.0),
                     1.0e-4));

    // 최대를 넘는 속도에서 입력이 있으면 감속하되 그 이상 가속하지 않는다.
    CHECK(world.With<FloatingPawnMovement>(movement, [&](FloatingPawnMovement& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(OverSpeed, 0.0, 0.0)));
    }));
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(OverSpeed - OneFrameDeceleration, 0.0, 0.0),
                     1.0e-4));
    // 조금 넘친 속도(1250)는 감속이 최대 아래로 내리지 않는다 — 최대에서 멈춘다.
    constexpr double SlightOverSpeed = 1250.0;
    CHECK(world.With<FloatingPawnMovement>(movement, [&](FloatingPawnMovement& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(SlightOverSpeed, 0.0, 0.0)));
    }));
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(maxSpeed, 0.0, 0.0), 1.0e-4));

    // 아날로그 0.5: 가속도 절반이고 최대 속도는 600 이하다(turning이 입력 크기 × |v| 쪽으로 당겨
    // UE처럼 600보다 낮은 데서 머문다).
    CHECK(world.With<FloatingPawnMovement>(
        movement, [&](FloatingPawnMovement& value) noexcept { value.StopMovementImmediately(); }));
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0), 0.5);
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(OneFrameAcceleration * 0.5, 0.0, 0.0),
                     1.0e-4));
    for (int frame = 0; frame < SaturateFrames; ++frame) {
        Push(world, pawn, Vec3d(1.0, 0.0, 0.0), 0.5);
        fixture.Frames(1);
    }

    const double analogSpeed = VelocityOf(world, movement).x;
    CHECK(analogSpeed > OneFrameAcceleration && analogSpeed <= maxSpeed * 0.5 + 1.0e-4);
    CHECK(world.With<FloatingPawnMovement>(movement, [](FloatingPawnMovement& value) noexcept {
        CHECK(!value.SetMaxSpeed(-1.0));
        CHECK(!value.SetTurningBoost(-1.0));
        CHECK(!value.SetAcceleration(NAN));
    }));
}

// 34.7절: Controller가 없으면 움직이지 않는다(UE Controller && IsLocalController).
// PlayerController가 조종하는 기본 Pawn은 입력으로 움직인다.
TEST(PawnMovement_FloatingNeedsLocalController) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto lone = world.SpawnActor<MovingPawn>();
    REQUIRE(lone);
    const ObjectHandle loneMovement = MovementOf(world, lone.Value());
    REQUIRE(!loneMovement.IsNull());
    const Vec3d loneStart = LocationOf(world, lone.Value());
    Push(world, lone.Value(), Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, loneMovement), Vec3d()));
    CHECK(NearVector(LocationOf(world, lone.Value()), loneStart));

    const ObjectHandle player = fixture.PlayerController();
    REQUIRE(!player.IsNull());
    auto playerPawn = world.With<Controller>(
        player, [](Controller& value) noexcept { return value.PawnHandle(); });
    REQUIRE(playerPawn && !playerPawn.Value().IsNull());
    CHECK(world.With<Controller>(player, [](Controller& value) noexcept {
        CHECK(value.IsPlayerController() && value.IsLocalPlayerController());
    }));
    const ObjectHandle playerMovement = MovementOf(world, playerPawn.Value());
    REQUIRE(!playerMovement.IsNull());
    Push(world, playerPawn.Value(), Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, playerMovement), Vec3d(OneFrameAcceleration, 0.0, 0.0),
                     1.0e-4));
}

// 34.7절: Spectator 감속 기본은 12000이고, ignoreTimeDilation이면 World 시간 배율을 무시한다.
TEST(PawnMovement_SpectatorIgnoresTimeDilation) {
    Fixture fixture;
    MovingPawn::spectator = true;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle slow;
    ObjectHandle fast;
    ObjectHandle controller;
    REQUIRE(SpawnPossessed(world, slow, controller));
    REQUIRE(SpawnPossessed(world, fast, controller));
    const ObjectHandle slowMovement = MovementOf(world, slow);
    const ObjectHandle fastMovement = MovementOf(world, fast);
    REQUIRE(!slowMovement.IsNull() && !fastMovement.IsNull());
    CHECK(
        world.With<SpectatorPawnMovement>(fastMovement, [](SpectatorPawnMovement& value) noexcept {
            CHECK(Near(value.Deceleration(), SpectatorPawnMovement::DefaultSpectatorDeceleration));
            value.SetIgnoreTimeDilation(true);
        }));
    REQUIRE(world.Clock().SetTimeScale(HalfTimeScale));
    Push(world, slow, Vec3d(1.0, 0.0, 0.0));
    Push(world, fast, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, slowMovement),
                     Vec3d(OneFrameAcceleration * HalfTimeScale, 0.0, 0.0), 1.0e-4));
    CHECK(
        NearVector(VelocityOf(world, fastMovement), Vec3d(OneFrameAcceleration, 0.0, 0.0), 1.0e-4));
}

// 34.7절: 경로를 따르는 AI는 입력을 적용하지 않고 최대 속도로 자르기만 한다.
// useAccelerationForPaths면 입력을 적용한다.
TEST(PawnMovement_PathFollowingAiClampsSpeed) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle pawn;
    ObjectHandle controller;
    REQUIRE(SpawnPossessed<PathAi>(world, pawn, controller));
    const ObjectHandle movement = MovementOf(world, pawn);
    REQUIRE(!movement.IsNull());
    CHECK(world.With<FloatingPawnMovement>(movement, [](FloatingPawnMovement& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(OverSpeed, 0.0, 0.0)));
    }));
    Push(world, pawn, Vec3d(0.0, 1.0, 0.0));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement),
                     Vec3d(FloatingPawnMovement::DefaultMaxSpeed, 0.0, 0.0), 1.0e-4));
    CHECK(world.With<FloatingPawnMovement>(movement, [](FloatingPawnMovement& value) noexcept {
        // 입력은 소비되지 않았다.
        CHECK(NearVector(value.PendingInputVector(), Vec3d(0.0, 1.0, 0.0)));
        NavMovementProperties properties = value.GetNavMovementProperties();
        properties.useAccelerationForPaths = true;
        CHECK(value.SetNavMovementProperties(properties));
        value.StopMovementImmediately();
    }));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(0.0, OneFrameAcceleration, 0.0), 1.0e-4));
}

// 34.6절: Pawn 소비는 이동 컴포넌트로 간다. 조종이 바뀌면(UnPossess·Possess → Restart) 쌓인 입력과
// 속도를 버린다.
TEST(PawnMovement_PossessClearsInputAndVelocity) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle pawn;
    ObjectHandle controller;
    REQUIRE(SpawnPossessed(world, pawn, controller));
    const ObjectHandle movement = MovementOf(world, pawn);
    REQUIRE(!movement.IsNull());
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    CHECK(world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        CHECK(NearVector(value.ConsumeMovementInputVector(), Vec3d(1.0, 0.0, 0.0)));
    }));
    CHECK(world.With<FloatingPawnMovement>(movement, [](FloatingPawnMovement& value) noexcept {
        CHECK(NearVector(value.LastInputVector(), Vec3d(1.0, 0.0, 0.0)));
        CHECK(value.SetVelocity(Vec3d(100.0, 0.0, 0.0)));
    }));

    // UnPossess는 입력을 버린다.
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    CHECK(
        world.With<Controller>(controller, [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(world.With<Pawn>(pawn, [](Pawn& value) noexcept {
        CHECK(NearVector(value.PendingMovementInputVector(), Vec3d()));
    }));

    // 다시 Possess하면 Restart가 이동을 멈춘다.
    CHECK(world.With<Controller>(controller,
                                 [&](Controller& value) noexcept { return value.Possess(pawn); }));
    CHECK(NearVector(VelocityOf(world, movement), Vec3d()));
}

// 26.3절·34.7절: 갱신 대상이 파괴되면 다음 Tick에 대상·소유 Pawn을 푼다(Floating·Spectator — 기반
// Tick이 skip 판정보다 먼저다).
TEST(PawnMovement_DestroyedTargetIsReleased) {
    for (const bool spectator : {false, true}) {
        Fixture fixture;
        MovingPawn::spectator = spectator;
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        ObjectHandle pawn;
        ObjectHandle controller;
        REQUIRE(SpawnPossessed(world, pawn, controller));
        const ObjectHandle movement = MovementOf(world, pawn);
        REQUIRE(!movement.IsNull());
        auto root =
            world.With<Actor>(pawn, [](Actor& actor) noexcept { return actor.RootComponent(); });
        REQUIRE(root && !root.Value().IsNull());
        REQUIRE(world.DestroyComponent(root.Value()));
        Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(2);
        CHECK(world.With<FloatingPawnMovement>(movement, [](FloatingPawnMovement& value) noexcept {
            CHECK(value.UpdatedComponent().IsNull());
            CHECK(value.PawnOwner().IsNull());
            CHECK(value.IsMoveInputIgnored());
        }));
    }
}

// WorldSettings 3.4.1절 Pawn TurnOff(UE APawn::TurnOff): Actor 충돌 끔, 이동 즉시 정지·Tick 끔. 그
// 뒤 입력은 움직이지 않는다.
TEST(PawnMovement_TurnOffStopsMovementAndCollision) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle pawn;
    ObjectHandle controller;
    REQUIRE(SpawnPossessed(world, pawn, controller));
    const ObjectHandle movement = MovementOf(world, pawn);
    REQUIRE(!movement.IsNull());
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    REQUIRE(VelocityOf(world, movement).x > 0.0);
    // 시뮬레이션하는 primitive도 끈다(DisableComponentsSimulatePhysics).
    auto box = world.AddComponent<BoxComponent>(pawn);
    REQUIRE(box);
    REQUIRE(world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        value.SetEnableGravity(false);
        value.SetSimulatePhysics(true);
    }));

    REQUIRE(world.With<Pawn>(pawn, [](Pawn& value) noexcept { value.TurnOff(); }));
    auto simulating = world.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
        return value.GetBodySettings().simulatePhysics;
    });
    CHECK(simulating && !simulating.Value());
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(), 0.0));
    auto ticking = world.With<Component>(
        movement, [](Component& value) noexcept { return value.IsTickEnabled(); });
    CHECK(ticking && !ticking.Value());
    CHECK(!world.IsActorCollisionEnabled(pawn));
    const Vec3d stopped = LocationOf(world, pawn);
    Push(world, pawn, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(2);
    CHECK(NearVector(LocationOf(world, pawn), stopped));
}

} // namespace gameplay_pawn_movement_tests_file
