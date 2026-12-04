#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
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

// 캐릭터 이동 시험이다(Docs/Design/EngineRuntime 35장, CM13a). 앞쪽은 물리 장면 없는 World의
// 상태·수식(설정·중력 방향·모드 상태 머신·날기·낙하·힘·회전), 뒤쪽은 PhysicsWorldSubsystem을 넣은
// World의 충돌 이동(걷기·제동·계단·난간·점프·착지·옆 중력)이다.
using namespace rocks;
namespace gameplay_character_movement_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
constexpr double GravityZ = -980.0;
// 바닥(윗면 z 0) 위 capsule 중심 높이다(반 높이 88 + 평균 바닥 거리 2.15 — UE AdjustFloorHeight).
constexpr double StandHeight =
    Character::DefaultCapsuleHalfHeight +
    (CharacterMovementComponent::MinFloorDist + CharacterMovementComponent::MaxFloorDist) * 0.5;
// 바닥 높이 허용 오차(cm — 바닥 거리 범위 [1.9, 2.4]와 Jolt 여유)다.
constexpr double HeightTolerance = 0.6;
constexpr double FloorHalfExtent = 2000.0;
constexpr double FloorHalfThickness = 50.0;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

// 정적 상자 하나를 가진 Actor다(바닥·계단·벽).
class BlockActor final : public Actor {
    ROCKS_NATIVE_TYPE(BlockActor, Actor, 0x6e1b4d8f20a7c359ull, 0x9d3f72a05c8e41b6ull)

public:
    explicit BlockActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 캐릭터가 밟고 서기를 거절하는 상자 Actor다(UE CanBeBaseForCharacter 거짓 → JumpOff).
class RejectBaseActor final : public Actor {
    ROCKS_NATIVE_TYPE(RejectBaseActor, Actor, 0x3c8a51e7d09f24b6ull, 0xa47e0d2b9f6c1385ull)

public:
    explicit RejectBaseActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    bool CanBeBaseForCharacter(ObjectHandle) const noexcept override {
        return false;
    }
};

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<BlockActor>(types);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    auto rejecting = RegisterNativeClass<RejectBaseActor>(types);
    return rejecting ? Result<void>::Success() : Result<void>::Failure(rejecting.Error());
}

struct Fixture {
    explicit Fixture(bool withPhysics) noexcept {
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

    // 정적 상자(중심 at, 반폭 halfExtent)다.
    ObjectHandle Block(const Vec3d& at, const Vec3d& halfExtent) noexcept {
        return Box<BlockActor>(at, halfExtent, ComponentMobility::Static, false);
    }

    // 상자 Actor다(mobility, 시뮬레이션 여부 — 움직이는 바닥·밀리는 상자).
    template <class ActorType>
    ObjectHandle Box(const Vec3d& at, const Vec3d& halfExtent, ComponentMobility mobility,
                     bool simulate, const Rotator<double>& rotation = Rotator<double>()) noexcept {
        World& world = Current();
        auto actor = world.SpawnActorDeferred<ActorType>();
        if (!actor) {
            return {};
        }

        auto box = world.AddComponent<BoxComponent>(actor.Value());
        if (!box) {
            return {};
        }

        (void)world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
            value.SetMobility(mobility);
            (void)value.SetBoxExtent(halfExtent);
            (void)value.SetRelativeLocation(at);
            (void)value.SetRelativeRotation(rotation.ToQuaternion());
            if (simulate) {
                value.SetSimulatePhysics(true);
            }
        });
        if (!world.FinishSpawning(actor.Value())) {
            return {};
        }

        return box.Value();
    }

    // 윗면 z = top인 넓은 바닥이다.
    ObjectHandle Floor(double top = 0.0) noexcept {
        return Block(Vec3d(0.0, 0.0, top - FloorHalfThickness),
                     Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness));
    }

    // Character를 at에 놓고 AI Controller가 조종하게 한다(Possess → Restart → 기본 모드).
    bool SpawnCharacter(const Vec3d& at, ObjectHandle& character, ObjectHandle& movement) noexcept {
        World& world = Current();
        auto spawned = world.SpawnActor<Character>(
            SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
        auto ai = world.SpawnActor<AiController>();
        if (!spawned || !ai) {
            return false;
        }

        character = spawned.Value();
        controller = ai.Value();
        auto handle = world.With<Character>(
            character, [](Character& value) noexcept { return value.CharacterMovementHandle(); });
        if (!handle || handle.Value().IsNull()) {
            return false;
        }

        movement = handle.Value();
        return world
            .With<Controller>(controller,
                              [&](Controller& value) noexcept { return value.Possess(character); })
            .IsOk();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    ObjectHandle controller;
};

template <class Call>
bool WithMovement(World& world, ObjectHandle movement, Call&& call) noexcept {
    return world
        .With<CharacterMovementComponent>(
            movement, [&](CharacterMovementComponent& value) noexcept { call(value); })
        .IsOk();
}

Vec3d VelocityOf(World& world, ObjectHandle movement) noexcept {
    Vec3d velocity;
    (void)WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        velocity = value.Velocity();
    });
    return velocity;
}

MovementMode ModeOf(World& world, ObjectHandle movement) noexcept {
    MovementMode mode = MovementMode::None;
    (void)WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        mode = value.GetMovementMode();
    });
    return mode;
}

Vec3d LocationOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Vec3d();
    }

    auto location = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    return location ? location.Value() : Vec3d();
}

double YawOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return 0.0;
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    if (!rotation) {
        return 0.0;
    }

    auto rotator = Rotator<double>::TryFromQuaternion(rotation.Value());
    return rotator ? rotator.Value().yaw : 0.0;
}

void Push(World& world, ObjectHandle character, const Vec3d& direction) noexcept {
    CHECK(world.With<Pawn>(character,
                           [&](Pawn& value) noexcept { value.AddMovementInput(direction); }));
}

// 모드 변경 기록이다(이벤트 필드).
struct ModeRecord {
    int32 changes = 0;
    MovementMode lastPrevious = MovementMode::None;
    int32 landed = 0;
    int32 jumped = 0;
    int32 apex = 0;
};

bool Watch(World& world, ObjectHandle character, ModeRecord* record) noexcept {
    return world
        .With<Character>(
            character,
            [record](Character& value) noexcept {
                return value.movementModeChanged
                           .TryAddLambda([record](MovementMode previous, uint8) noexcept {
                               ++record->changes;
                               record->lastPrevious = previous;
                           })
                           .IsOk() &&
                       value.landed
                           .TryAddLambda([record](const HitResult&) noexcept { ++record->landed; })
                           .IsOk() &&
                       value.jumped.TryAddLambda([record]() noexcept { ++record->jumped; })
                           .IsOk() &&
                       value.jumpApexReached.TryAddLambda([record]() noexcept { ++record->apex; })
                           .IsOk();
            })
        .IsOk();
}

} // namespace

// 35.3절: UE 기본값, 설정 검증, 걷기 경사 각도와 Z.
TEST(CharacterMovement_DefaultsAndSettings) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        const CharacterMovementSettings& s = value.Settings();
        CHECK(Near(s.maxWalkSpeed, 600.0) && Near(s.maxAcceleration, 2048.0));
        CHECK(Near(s.jumpZVelocity, 420.0) && Near(s.maxStepHeight, 45.0));
        CHECK(Near(s.groundFriction, 8.0) && Near(s.brakingDecelerationWalking, 2048.0));
        CHECK(Near(s.airControl, 0.05) && Near(s.walkableFloorZ, 0.71));
        CHECK(Near(value.WalkableFloorAngle(), 44.765, 1.0e-3));
        CHECK(value.SetWalkableFloorAngle(30.0));
        CHECK(Near(value.Settings().walkableFloorZ, math::Cos(math::DegreesToRadians(30.0))));
        CHECK(value.SetWalkableFloorAngle(120.0));
        CHECK(Near(value.Settings().walkableFloorZ, 0.0, 1.0e-9));
        CharacterMovementSettings bad = value.Settings();
        bad.maxSimulationIterations = 0;
        CHECK(!value.SetSettings(bad));
        bad = value.Settings();
        bad.walkableFloorZ = 1.5;
        CHECK(!value.SetSettings(bad));
        CHECK(!value.SetMaxWalkSpeed(-1.0));
        CHECK(value.CharacterOwner() == value.PawnOwner());
    }));
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.UsesControllerRotationYaw() && !value.UsesControllerRotationPitch());
        CHECK(value.JumpMaxCount() == 1 && Near(value.JumpMaxHoldTime(), 0.0));
        CHECK(!value.SetJumpMaxCount(0) && !value.SetJumpMaxHoldTime(-1.0));
    }));
    CHECK(world.With<CapsuleComponent>(
        [&] {
            auto capsule = world.With<Character>(character, [](Character& value) noexcept {
                return value.CapsuleComponentHandle();
            });
            return capsule ? capsule.Value() : ObjectHandle{};
        }(),
        [](CapsuleComponent& capsule) noexcept {
            CHECK(Near(capsule.ScaledCapsuleRadius(), Character::DefaultCapsuleRadius));
            CHECK(Near(capsule.ScaledCapsuleHalfHeight(), Character::DefaultCapsuleHalfHeight));
            CHECK(capsule.CanCharacterStepUpOn() == CanBeCharacterBase::No);
        }));
}

// 35.5절: 중력 방향 바꾸기와 중력 공간 도우미.
TEST(CharacterMovement_GravityDirection) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(!value.HasCustomGravity());
        CHECK(Near(value.GravityZ(), GravityZ));
        CHECK(Near(value.GravitySpaceZ(Vec3d(1.0, 2.0, 3.0)), 3.0));
        CHECK(value.SetGravityDirection(Vec3d(2.0, 0.0, 0.0)));
        CHECK(value.HasCustomGravity());
        CHECK(NearVector(value.GravityDirection(), Vec3d(1.0, 0.0, 0.0)));
        // 위는 −X다.
        CHECK(Near(value.GravitySpaceZ(Vec3d(-5.0, 1.0, 0.0)), 5.0));
        CHECK(NearVector(value.ProjectToGravityFloor(Vec3d(3.0, 1.0, 2.0)), Vec3d(0.0, 1.0, 2.0)));
        Vec3d vector(3.0, 1.0, 2.0);
        value.SetGravitySpaceZ(vector, 7.0);
        CHECK(NearVector(vector, Vec3d(-7.0, 1.0, 2.0)));
        CHECK(NearVector(value.RotateGravityToWorld(Vec3d(0.0, 0.0, 1.0)), Vec3d(-1.0, 0.0, 0.0),
                         1.0e-9));
        CHECK(NearVector(value.RotateWorldToGravity(Vec3d(-1.0, 0.0, 0.0)), Vec3d(0.0, 0.0, 1.0),
                         1.0e-9));
        CHECK(!value.SetGravityDirection(Vec3d()));
        CHECK(value.SetGravityDirection(Vec3d(0.0, 0.0, -1.0)));
        CHECK(!value.HasCustomGravity());
    }));
}

// 35.4절: Possess → 기본 모드(바닥 없음 → Falling), 모드 변경 이벤트, None은 속도를 버린다.
TEST(CharacterMovement_ModeStateMachine) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto spawned = world.SpawnActor<Character>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 500.0), Vec3d::One())));
    REQUIRE(spawned);
    const ObjectHandle character = spawned.Value();
    ModeRecord record;
    REQUIRE(Watch(world, character, &record));
    auto movementHandle = world.With<Character>(
        character, [](Character& value) noexcept { return value.CharacterMovementHandle(); });
    REQUIRE(movementHandle);
    const ObjectHandle movement = movementHandle.Value();
    CHECK(ModeOf(world, movement) == MovementMode::None);
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(character); }));
    // 걷기를 시도했지만 바닥이 없어 떨어진다(None → Walking → Falling).
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(record.changes == 2 && record.lastPrevious == MovementMode::Walking);
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Flying);
        CHECK(value.IsFlying() && !value.IsFalling());
        // NavWalking은 내비 전에는 Walking이다(바닥이 없어도 다음 PhysWalking까지 Walking — UE).
        value.SetMovementMode(MovementMode::NavWalking);
        CHECK(value.GetMovementMode() == MovementMode::Walking);
        value.SetMovementMode(MovementMode::Custom, 3);
        CHECK(value.CustomMovementMode() == 3);
        CHECK(value.SetVelocity(Vec3d(10.0, 0.0, 0.0)));
        value.SetMovementMode(MovementMode::None);
        CHECK(NearVector(value.Velocity(), Vec3d()));
    }));
    // Flying, Walking, Custom, None.
    CHECK(record.changes == 6);
}

// 35.5절: 날기는 가속 2048로 빨라지고 입력이 없으면 유체 마찰(0.15 × 2)로 준다.
TEST(CharacterMovement_FlyingAcceleratesAndBrakes) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Flying);
        CHECK(value.SetVelocity(Vec3d()));
    }));
    const Vec3d start = LocationOf(world, character);
    Push(world, character, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    const double oneFrame = 2048.0 * FrameSeconds;
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(oneFrame, 0.0, 0.0), 1.0e-6));
    CHECK(Near(LocationOf(world, character).x - start.x, oneFrame * FrameSeconds, 1.0e-6));
    // 600에서 입력 없이 한 프레임: 제동 마찰 0.15 × 2(substep 하나) 뒤 유체 마찰 0.15.
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(600.0, 0.0, 0.0)));
    }));
    fixture.Frames(1);
    const double friction = 0.5 * CharacterMovementComponent::DefaultFluidFriction;
    const double braked =
        600.0 * (1.0 - friction * 2.0 * FrameSeconds) * (1.0 - friction * FrameSeconds);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(braked, 0.0, 0.0), 1.0e-6));
}

// 35.7절: 낙하는 중점 적분(정확한 포물선)이고 종단 속도 4000에서 멈춘다. 공중 조작은 boost 0.1이다.
TEST(CharacterMovement_FallingParabolaAndTerminal) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 5000.0), character, movement));
    REQUIRE(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetVelocity(Vec3d()));
    }));
    const Vec3d start = LocationOf(world, character);
    constexpr int FallFrames = 30;
    fixture.Frames(FallFrames);
    const double time = FallFrames * FrameSeconds;
    CHECK(Near(VelocityOf(world, movement).z, GravityZ * time, 1.0e-6));
    CHECK(Near(LocationOf(world, character).z - start.z, 0.5 * GravityZ * time * time, 1.0e-6));
    // 종단 속도.
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(0.0, 0.0, -5000.0)));
    }));
    fixture.Frames(1);
    CHECK(Near(VelocityOf(world, movement).z, -CharacterMovementComponent::DefaultTerminalVelocity,
               1.0e-6));
    // 거의 멈춘 수평 속도에서 공중 조작은 boost(×2)다.
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetVelocity(Vec3d()));
    }));
    Push(world, character, Vec3d(1.0, 0.0, 0.0));
    fixture.Frames(1);
    CHECK(Near(VelocityOf(world, movement).x, 2048.0 * 0.05 * 2.0 * FrameSeconds, 1.0e-6));
}

// 35.5절: 충격량(÷ mass)·힘·launch.
TEST(CharacterMovement_ImpulseForceAndLaunch) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 5000.0), character, movement));
    // Custom 모드는 PhysCustom이 비어 속도가 그대로라 쌓인 힘만 보인다.
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Custom);
        CHECK(value.SetVelocity(Vec3d()));
        value.AddImpulse(Vec3d(100.0, 0.0, 0.0));
        value.AddImpulse(Vec3d(0.0, 5.0, 0.0), true);
        value.AddForce(Vec3d(0.0, 0.0, 6000.0));
    }));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(1.0, 5.0, 60.0 * FrameSeconds), 1.0e-9));
    // launch는 다음 이동에서 그 속도로 Falling이다.
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        value.LaunchCharacter(Vec3d(300.0, 0.0, 500.0), true, true);
    }));
    fixture.Frames(1);
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(NearVector(VelocityOf(world, movement),
                     Vec3d(300.0, 0.0, 500.0 + GravityZ * FrameSeconds), 1.0e-6));
}

// 35.5절: orientRotationToMovement는 가속 방향으로 rotationRate(360/s)만큼 돈다. FaceRotation은
// 쓰는 성분만 따른다.
TEST(CharacterMovement_RotationFollowsAcceleration) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Flying);
        value.SetOrientRotationToMovement(true);
    }));
    Push(world, character, Vec3d(0.0, 1.0, 0.0));
    fixture.Frames(1);
    CHECK(Near(YawOf(world, character), 360.0 * FrameSeconds, 1.0e-6));
    CHECK(world.With<Pawn>(character, [](Pawn& value) noexcept {
        value.FaceRotation(Rotator<double>(20.0, 45.0, 0.0), FrameSeconds);
    }));
    CHECK(Near(YawOf(world, character), 45.0, 1.0e-6));
}

// 35.6·35.7절: 바닥 위에 서고(평균 바닥 거리), 걸어서 최대 속도에 닿고, 입력을 떼면 멈춘다.
TEST(CharacterMovement_WalksAndBrakesOnFloor) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(world.GetPhysicsScene() != nullptr);
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    fixture.Frames(2);
    CHECK(Near(LocationOf(world, character).z, StandHeight, HeightTolerance));
    constexpr int WalkFrames = 40;
    for (int frame = 0; frame < WalkFrames; ++frame) {
        Push(world, character, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(1);
    }

    CHECK(Near(VelocityOf(world, movement).x, 600.0, 1.0e-3));
    CHECK(Near(LocationOf(world, character).z, StandHeight, HeightTolerance));
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    constexpr int BrakeFrames = 40;
    fixture.Frames(BrakeFrames);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d()));
}

// 35.7절: 45 cm 이하 계단은 오르고, 그보다 높은 벽에는 막힌다.
TEST(CharacterMovement_StepsUpButNotWalls) {
    // maxStepHeight 45 경계: 44는 오르고 47은 막힌다.
    constexpr double StepHeight = 44.0;
    constexpr double StepFrontX = 200.0;
    constexpr int ClimbFrames = 90;
    {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        REQUIRE(!fixture
                     .Block(Vec3d(StepFrontX + 500.0, 0.0, StepHeight * 0.5),
                            Vec3d(500.0, 500.0, StepHeight * 0.5))
                     .IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        for (int frame = 0; frame < ClimbFrames; ++frame) {
            Push(world, character, Vec3d(1.0, 0.0, 0.0));
            fixture.Frames(1);
        }

        const Vec3d at = LocationOf(world, character);
        CHECK(at.x > StepFrontX + Character::DefaultCapsuleRadius);
        CHECK(Near(at.z, StandHeight + StepHeight, HeightTolerance));
        CHECK(ModeOf(world, movement) == MovementMode::Walking);
    }

    {
        constexpr double WallHeight = 47.0;
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        REQUIRE(!fixture
                     .Block(Vec3d(StepFrontX + 500.0, 0.0, WallHeight * 0.5),
                            Vec3d(500.0, 500.0, WallHeight * 0.5))
                     .IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        for (int frame = 0; frame < ClimbFrames; ++frame) {
            Push(world, character, Vec3d(1.0, 0.0, 0.0));
            fixture.Frames(1);
        }

        const Vec3d at = LocationOf(world, character);
        CHECK(Near(at.x, StepFrontX - Character::DefaultCapsuleRadius, 1.5));
        CHECK(Near(at.z, StandHeight, HeightTolerance));
    }
}

// 35.7절: 난간에서 걸어 내려가 떨어지고 아래 바닥에 착지한다(landed 이벤트, Walking).
// canWalkOffLedges가 거짓이면 난간에서 멈춘다.
TEST(CharacterMovement_WalksOffLedgeAndLands) {
    constexpr double LedgeX = 150.0;
    constexpr double DropHeight = 100.0;
    constexpr int WalkFrames = 90;
    for (const bool canWalkOff : {true, false}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        // 아래 바닥(z −100)과 x < 150까지인 위 단(z 0).
        REQUIRE(!fixture.Floor(-DropHeight).IsNull());
        REQUIRE(!fixture
                     .Block(Vec3d(LedgeX - 1000.0, 0.0, -DropHeight * 0.5),
                            Vec3d(1000.0, 1000.0, DropHeight * 0.5))
                     .IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        ModeRecord record;
        REQUIRE(Watch(world, character, &record));
        CHECK(
            WithMovement(world, movement, [canWalkOff](CharacterMovementComponent& value) noexcept {
                CharacterMovementSettings settings = value.Settings();
                settings.canWalkOffLedges = canWalkOff;
                CHECK(value.SetSettings(settings));
            }));
        for (int frame = 0; frame < WalkFrames; ++frame) {
            Push(world, character, Vec3d(1.0, 0.0, 0.0));
            fixture.Frames(1);
        }

        const Vec3d at = LocationOf(world, character);
        CHECK(ModeOf(world, movement) == MovementMode::Walking);
        if (canWalkOff) {
            CHECK(record.landed == 1);
            CHECK(Near(at.z, StandHeight - DropHeight, HeightTolerance));
            CHECK(at.x > LedgeX);
        } else {
            // 모서리에 반구가 걸친 동안은 바닥이라 조금 내려앉는다(UE와 같다 — 그래서 UE에
            // useFlatBaseForFloorChecks가 있다). 떨어지지는 않는다.
            CHECK(record.landed == 0);
            CHECK(at.z <= StandHeight + HeightTolerance);
            CHECK(at.z > StandHeight - Character::DefaultCapsuleRadius);
            CHECK(at.x < LedgeX + Character::DefaultCapsuleRadius);
            // 정면으로 밀면 가장자리 법선을 따라 미끄러질 성분이 없어 옆으로 가지 않는다(UE
            // GetLedgeMove — bLedgeMovementDetectEdgeNormal).
            CHECK(math::Abs(at.y) < 1.0);
        }
    }
}

// 35.2·35.7절: 점프 높이는 v²/2g(420²/1960 = 90 cm), 이벤트(jumped·꼭대기·landed), 두 번 점프.
TEST(CharacterMovement_JumpHeightAndEvents) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    ModeRecord record;
    REQUIRE(Watch(world, character, &record));
    fixture.Frames(2);
    const double groundZ = LocationOf(world, character).z;
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetNotifyApex(true);
    }));
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.CanJump());
        value.Jump();
    }));
    double peak = groundZ;
    constexpr int AirFrames = 70;
    for (int frame = 0; frame < AirFrames; ++frame) {
        fixture.Frames(1);
        peak = math::Max(peak, LocationOf(world, character).z);
    }

    const double expectedHeight = 420.0 * 420.0 / (2.0 * 980.0);
    CHECK(Near(peak - groundZ, expectedHeight, 0.5));
    CHECK(record.jumped == 1 && record.apex == 1 && record.landed == 1);
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.JumpCurrentCount() == 0);
        // 공중에서 한 번 더 뛸 수 있게 한다.
        CHECK(value.SetJumpMaxCount(2));
        value.Jump();
    }));
    fixture.Frames(1);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.JumpCurrentCount() == 1);
        value.StopJumping();
        value.Jump();
    }));
    fixture.Frames(1);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.JumpCurrentCount() == 2);
        CHECK(!value.CanJump());
    }));
    CHECK(record.jumped == 3);
    CHECK(VelocityOf(world, movement).z > 400.0);
}

// 35.5·35.7절: 옆 중력(+X)이면 +X 벽으로 떨어져 그 벽 위를 걷는다.
TEST(CharacterMovement_SidewaysGravityLandsOnWall) {
    constexpr double WallFaceX = 300.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(
        !fixture.Block(Vec3d(WallFaceX + 100.0, 0.0, 0.0), Vec3d(100.0, 2000.0, 2000.0)).IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 0.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetGravityDirection(Vec3d(1.0, 0.0, 0.0)));
        value.SetMovementMode(MovementMode::Falling);
    }));
    // capsule을 중력 방향으로 세운다(중력 공간 위 = −X).
    CHECK(world.With<Pawn>(character, [](Pawn& value) noexcept {
        value.SetUseControllerRotation(false, false, false);
    }));
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root);
    CHECK(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(scene.WorldLocation(),
                                                 Rotator<double>(90.0, 0.0, 0.0).ToQuaternion());
    }));
    constexpr int FallFrames = 90;
    fixture.Frames(FallFrames);
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    CHECK(Near(LocationOf(world, character).x, WallFaceX - StandHeight, HeightTolerance));
}

// 35.5절: 걷기·낙하는 위아래 입력을 버리고(날기는 둔다), 입력은 최대 가속 × clamp(입력, 1)이다.
TEST(CharacterMovement_InputConstraintAndScale) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Walking);
        CHECK(NearVector(value.ConstrainInputAcceleration(Vec3d(1.0, 0.0, 1.0)),
                         Vec3d(1.0, 0.0, 0.0)));
        value.SetMovementMode(MovementMode::Flying);
        CHECK(NearVector(value.ConstrainInputAcceleration(Vec3d(1.0, 0.0, 1.0)),
                         Vec3d(1.0, 0.0, 1.0)));
        CHECK(NearVector(value.ScaleInputAcceleration(Vec3d(0.5, 0.0, 0.0)),
                         Vec3d(1024.0, 0.0, 0.0)));
        CHECK(NearVector(value.ScaleInputAcceleration(Vec3d(3.0, 4.0, 0.0)),
                         Vec3d(2048.0 * 0.6, 2048.0 * 0.8, 0.0)));
        CharacterMovementSettings bad = value.Settings();
        bad.airControl = -0.1;
        CHECK(!value.SetSettings(bad));
        bad = value.Settings();
        bad.brakingSubStepTime = 0.1;
        CHECK(!value.SetSettings(bad));
        bad = value.Settings();
        bad.maxJumpApexAttemptsPerSimulation = 5;
        CHECK(!value.SetSettings(bad));
    }));
}

// 35.5절: 모드 None에서는 충격량·힘·launch를 받지 않는다.
TEST(CharacterMovement_NoneModeIgnoresForces) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::None);
        value.AddImpulse(Vec3d(1000.0, 0.0, 0.0), true);
        value.AddForce(Vec3d(0.0, 1000.0, 0.0));
        value.Launch(Vec3d(0.0, 0.0, 1000.0));
        value.SetMovementMode(MovementMode::Custom);
    }));
    fixture.Frames(1);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d()));
    CHECK(ModeOf(world, movement) == MovementMode::Custom);
}

// 35.2절: Controller 없이도 runPhysicsWithNoController면 시작 때 기본 모드로 두고 떨어진다.
TEST(CharacterMovement_RunsWithoutController) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto deferred = world.SpawnActorDeferred<Character>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 500.0), Vec3d::One())));
    REQUIRE(deferred);
    auto movementHandle = world.With<Character>(deferred.Value(), [](Character& value) noexcept {
        return value.CharacterMovementHandle();
    });
    REQUIRE(movementHandle && !movementHandle.Value().IsNull());
    const ObjectHandle movement = movementHandle.Value();
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings settings = value.Settings();
        settings.runPhysicsWithNoController = true;
        CHECK(value.SetSettings(settings));
    }));
    REQUIRE(world.FinishSpawning(deferred.Value()));
    fixture.Frames(2);
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(LocationOf(world, deferred.Value()).z < 500.0);
}

// 35.2절: 캐릭터 capsule은 다른 캐릭터가 밟고 오르지 못한다(canCharacterStepUpOn No).
TEST(CharacterMovement_CannotStepOntoCharacters) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle first;
    ObjectHandle firstMovement;
    ObjectHandle second;
    ObjectHandle secondMovement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 500.0), first, firstMovement));
    REQUIRE(fixture.SpawnCharacter(Vec3d(500.0, 0.0, 500.0), second, secondMovement));
    auto capsule = world.With<Character>(
        first, [](Character& value) noexcept { return value.CapsuleComponentHandle(); });
    REQUIRE(capsule);
    CHECK(world.With<PrimitiveComponent>(capsule.Value(),
                                         [&](PrimitiveComponent& primitive) noexcept {
                                             CHECK(!primitive.CanCharacterStepUp(second));
                                         }));
    CHECK(world.With<Character>(
        first, [&](Character& value) noexcept { CHECK(!value.CanBeBaseForCharacter(second)); }));
}

// 35.2절: jumpMaxHoldTime 동안 누르고 있으면 위 속도가 jumpZVelocity 아래로 내려가지 않는다.
TEST(CharacterMovement_JumpHoldKeepsRising) {
    constexpr double HoldSeconds = 0.3;
    constexpr int HeldFrames = 10;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(2);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.SetJumpMaxHoldTime(HoldSeconds));
        value.Jump();
    }));
    fixture.Frames(HeldFrames);
    // hold 동안 매 프레임 420으로 되올리고 그 프레임 중력만 빠진다.
    CHECK(Near(VelocityOf(world, movement).z, 420.0 + GravityZ * FrameSeconds, 1.0e-6));
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.IsPressedJump());
        CHECK(value.JumpCurrentCount() == 1);
    }));
}

// --- CM13b(35.12절): 웅크림·움직이는 바닥·물리 상호작용 ---

namespace {

struct CrouchRecord {
    int32 started = 0;
    int32 ended = 0;
    double lastAdjust = 0.0;
};

bool WatchCrouch(World& world, ObjectHandle character, CrouchRecord* record) noexcept {
    return world
        .With<Character>(character,
                         [record](Character& value) noexcept {
                             return value.crouchStarted
                                        .TryAddLambda([record](double adjust, double) noexcept {
                                            ++record->started;
                                            record->lastAdjust = adjust;
                                        })
                                        .IsOk() &&
                                    value.crouchEnded
                                        .TryAddLambda([record](double adjust, double) noexcept {
                                            ++record->ended;
                                            record->lastAdjust = adjust;
                                        })
                                        .IsOk();
                         })
        .IsOk();
}

float CapsuleHalfHeightOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return 0.0f;
    }

    auto half = world.With<CapsuleComponent>(root.Value(), [](CapsuleComponent& capsule) noexcept {
        return capsule.UnscaledCapsuleHalfHeight();
    });
    return half ? half.Value() : 0.0f;
}

bool IsCrouchedNow(World& world, ObjectHandle character) noexcept {
    auto crouched = world.With<Character>(
        character, [](Character& value) noexcept { return value.IsCrouched(); });
    return crouched && crouched.Value();
}

void EnableCrouch(World& world, ObjectHandle movement) noexcept {
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings settings = value.Settings();
        settings.canCrouch = true;
        CHECK(value.SetSettings(settings));
    }));
}

void MoveBox(World& world, ObjectHandle box, const Vec3d& location,
             const Quatd& rotation) noexcept {
    CHECK(world.With<SceneComponent>(box, [&](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(location));
        CHECK(scene.SetRelativeRotation(rotation));
    }));
}

ObjectHandle BaseOf(World& world, ObjectHandle movement) noexcept {
    ObjectHandle base;
    (void)WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        base = value.MovementBase();
    });
    return base;
}

} // namespace

// 35.12절: canCrouch 기본 거짓이면 Crouch가 아무것도 하지 않는다. 켜면 다음 이동에서 capsule이
// 웅크린 높이(40)로 줄고 발 높이를 지키며(중심이 48 내려감), 점프할 수 없다. UnCrouch는 되돌린다.
TEST(CharacterMovement_CrouchShrinksAndRestoresCapsule) {
    constexpr double CrouchedHalfHeight = 40.0;
    constexpr double Adjust = Character::DefaultCapsuleHalfHeight - CrouchedHalfHeight;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    CrouchRecord record;
    REQUIRE(WatchCrouch(world, character, &record));
    fixture.Frames(2);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(!value.CanCrouch());
        value.Crouch();
    }));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(!value.WantsToCrouch());
    }));
    fixture.Frames(1);
    CHECK(!IsCrouchedNow(world, character));
    CHECK(record.started == 0);

    EnableCrouch(world, movement);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.CanCrouch());
        value.Crouch();
    }));
    fixture.Frames(1);
    CHECK(IsCrouchedNow(world, character));
    CHECK(Near(CapsuleHalfHeightOf(world, character), CrouchedHalfHeight));
    CHECK(Near(LocationOf(world, character).z, StandHeight - Adjust, HeightTolerance));
    CHECK(record.started == 1);
    CHECK(Near(record.lastAdjust, Adjust));
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(!value.CanJump());
        CHECK(!value.CanCrouch());
    }));
    // 웅크린 채 걷는 최대 속도는 maxWalkSpeedCrouched(300)다.
    for (int frame = 0; frame < 40; ++frame) {
        Push(world, character, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(1);
    }

    CHECK(Near(VelocityOf(world, movement).x, 300.0, 1.0e-3));
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.UnCrouch(); }));
    fixture.Frames(1);
    CHECK(!IsCrouchedNow(world, character));
    CHECK(Near(CapsuleHalfHeightOf(world, character), Character::DefaultCapsuleHalfHeight));
    CHECK(Near(LocationOf(world, character).z, StandHeight, HeightTolerance));
    CHECK(record.ended == 1);
    CHECK(Near(record.lastAdjust, Adjust));
}

// 35.12절: 머리 위가 막혀 있으면 UnCrouch해도 웅크린 채로 남는다.
TEST(CharacterMovement_UnCrouchBlockedByCeiling) {
    constexpr double CeilingBottom = 120.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    EnableCrouch(world, movement);
    fixture.Frames(1);
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.Crouch(); }));
    fixture.Frames(1);
    REQUIRE(IsCrouchedNow(world, character));
    // 웅크린 capsule 윗면(약 82)과 서 있는 윗면(약 178) 사이에 천장을 둔다.
    REQUIRE(
        !fixture.Block(Vec3d(0.0, 0.0, CeilingBottom + 50.0), Vec3d(500.0, 500.0, 50.0)).IsNull());
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.UnCrouch(); }));
    fixture.Frames(3);
    CHECK(IsCrouchedNow(world, character));
    CHECK(Near(CapsuleHalfHeightOf(world, character), 40.0));
}

// 35.12절: Movable 바닥 위에 서 있으면 바닥이 옮긴 만큼 따라 움직이고, 바닥이 돌면 그 중심을
// 따라 돌며 yaw도 같이 돈다(UpdateBasedMovement·UpdateBasedRotation).
TEST(CharacterMovement_FollowsMovingPlatform) {
    constexpr double PlatformTop = 0.0;
    constexpr double StepX = 2.0;
    constexpr int SlideFrames = 30;
    constexpr double TurnDegrees = 3.0;
    constexpr int TurnFrames = 30;
    constexpr double StartOffset = 100.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d platformHalf(400.0, 400.0, 50.0);
    Vec3d platformAt(0.0, 0.0, PlatformTop - 50.0);
    const ObjectHandle platform =
        fixture.Box<BlockActor>(platformAt, platformHalf, ComponentMobility::Movable, false);
    REQUIRE(!platform.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(StartOffset, 0.0, StandHeight), character, movement));
    fixture.Frames(2);
    CHECK(BaseOf(world, movement) == platform);
    const Vec3d start = LocationOf(world, character);
    for (int frame = 0; frame < SlideFrames; ++frame) {
        platformAt.x += StepX;
        MoveBox(world, platform, platformAt, Quatd::Identity());
        fixture.Frames(1);
    }

    const Vec3d slid = LocationOf(world, character);
    CHECK(Near(slid.x, start.x + StepX * SlideFrames, 0.01));
    CHECK(Near(slid.y, start.y, 0.01));
    CHECK(Near(slid.z, start.z, HeightTolerance));
    CHECK(BaseOf(world, movement) == platform);

    const double startYaw = YawOf(world, character);
    for (int frame = 1; frame <= TurnFrames; ++frame) {
        const Rotator<double> turn(0.0, TurnDegrees * frame, 0.0);
        MoveBox(world, platform, platformAt, turn.ToQuaternion());
        fixture.Frames(1);
    }

    // 바닥 중심에서 +X로 100이던 자리가 90도 돌아 +Y로 100이 된다.
    const Vec3d turned = LocationOf(world, character);
    const Vec3d offset = turned - platformAt;
    CHECK(Near(offset.x, slid.x - platformAt.x - StartOffset, 0.5));
    CHECK(Near(offset.y, slid.x - platformAt.x, 0.5));
    CHECK(Near(turned.z, start.z, HeightTolerance));
    CHECK(Near(YawOf(world, character), startYaw + TurnDegrees * TurnFrames, 0.5));
}

// 35.12절: 움직이는 바닥에서 뛰어오르면 바닥 속도(ComponentVelocity)를 물려받는다.
TEST(CharacterMovement_JumpFromPlatformImpartsVelocity) {
    constexpr double PlatformSpeed = 300.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    Vec3d platformAt(0.0, 0.0, -50.0);
    const ObjectHandle platform = fixture.Box<BlockActor>(platformAt, Vec3d(1000.0, 1000.0, 50.0),
                                                          ComponentMobility::Movable, false);
    REQUIRE(!platform.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(2);
    CHECK(world.With<SceneComponent>(platform, [](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(Vec3d(PlatformSpeed, 0.0, 0.0));
    }));
    for (int frame = 0; frame < 5; ++frame) {
        platformAt.x += PlatformSpeed * FrameSeconds;
        MoveBox(world, platform, platformAt, Quatd::Identity());
        fixture.Frames(1);
    }

    CHECK(Near(VelocityOf(world, movement).x, 0.0, 1.0e-6));
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.Jump(); }));
    fixture.Frames(1);
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(Near(VelocityOf(world, movement).x, PlatformSpeed, 1.0e-6));
    CHECK(BaseOf(world, movement).IsNull());
}

// 35.12절: base Actor가 밟기를 거절하면(CanBeBaseForCharacter 거짓) 그 자리에서 뛰어내린다
// (JumpOff — 수평 0.85 × 최대 속도 방향 (cos, sin, 0.5), 위 jumpOffJumpZFactor × jumpZVelocity).
TEST(CharacterMovement_JumpsOffRejectingBase) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor(-500.0).IsNull());
    REQUIRE(!fixture
                 .Box<RejectBaseActor>(Vec3d(0.0, 0.0, -50.0), Vec3d(300.0, 300.0, 50.0),
                                       ComponentMobility::Static, false)
                 .IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    // UE JumpOff: 최대 속도 비율 0.85, 방향 (cos, sin, 0.5)의 위 성분이다.
    constexpr double JumpOffSpeedFraction = 0.85;
    constexpr double JumpOffUpComponent = 0.5;
    const CharacterMovementSettings settings;
    const Vec3d velocity = VelocityOf(world, movement);
    const double jumpOffSpeed = settings.maxWalkSpeed * JumpOffSpeedFraction;
    const double horizontal = math::Sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    CHECK(Near(horizontal, jumpOffSpeed / math::Sqrt(1.0 + JumpOffUpComponent * JumpOffUpComponent),
               1.0e-6));
    CHECK(Near(velocity.z, settings.jumpOffJumpZFactor * settings.jumpZVelocity, 1.0e-6));
    CHECK(BaseOf(world, movement).IsNull());
}

// 35.12절: 시뮬레이션하는 상자에 부딪히며 걸으면 밀어낸다(ApplyImpactPhysicsForces). 대조군으로
// enablePhysicsInteraction을 끄면 접촉 해소만 남아 훨씬 덜 밀린다.
TEST(CharacterMovement_PushesSimulatingBox) {
    constexpr double BoxStartX = 200.0;
    constexpr int WalkFrames = 60;
    double pushed[2] = {0.0, 0.0};
    for (const bool interaction : {true, false}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        const ObjectHandle crate = fixture.Box<BlockActor>(
            Vec3d(BoxStartX, 0.0, 30.0), Vec3d(30.0, 30.0, 30.0), ComponentMobility::Movable, true);
        REQUIRE(!crate.IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        CHECK(WithMovement(world, movement,
                           [interaction](CharacterMovementComponent& value) noexcept {
                               CharacterMovementSettings settings = value.Settings();
                               settings.enablePhysicsInteraction = interaction;
                               CHECK(value.SetSettings(settings));
                           }));
        for (int frame = 0; frame < WalkFrames; ++frame) {
            Push(world, character, Vec3d(1.0, 0.0, 0.0));
            fixture.Frames(1);
        }

        auto crateAt = world.With<SceneComponent>(
            crate, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        REQUIRE(crateAt);
        pushed[interaction ? 0 : 1] = crateAt.Value().x - BoxStartX;
    }

    CHECK(pushed[0] > 20.0);
    CHECK(pushed[0] > pushed[1] + 20.0);
}

// 35.12절: 공중에서 UnCrouch하다 서 있는 capsule이 바닥에 걸리면 짧은 구 sweep으로 바닥을 찾아
// 그 위(바닥 거리 MinFloorDist / 2)로 올려 선다(UE UnCrouch의 공중 분기).
TEST(CharacterMovement_UnCrouchInAirLiftsAboveFloor) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    EnableCrouch(world, movement);
    fixture.Frames(1);
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.Crouch(); }));
    fixture.Frames(1);
    REQUIRE(IsCrouchedNow(world, character));
    // 웅크린 채 떨어지는 상태로 두고 일어선다(crouchMaintainsBaseLocation 거짓 — 공중 분기).
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Falling);
    }));
    CHECK(world.With<Character>(character, [](Character& value) noexcept { value.UnCrouch(); }));
    fixture.Frames(1);
    CHECK(!IsCrouchedNow(world, character));
    CHECK(Near(CapsuleHalfHeightOf(world, character), Character::DefaultCapsuleHalfHeight));
    // 구 바닥점 기준으로 88 + 0.95 근처에 선다(짧은 capsule을 반지름 높이로 잘못 잡으면 약 28
    // 높다).
    CHECK(Near(LocationOf(world, character).z,
               Character::DefaultCapsuleHalfHeight + CharacterMovementComponent::MinFloorDist / 2.0,
               1.5));
}

// 35.12절: 웅크림·움직이는 바닥 설정의 UE 기본값이다.
TEST(CharacterMovement_CrouchAndBaseDefaults) {
    const CharacterMovementSettings settings;
    CHECK(!settings.canCrouch);
    CHECK(settings.canJump);
    CHECK(settings.canWalk);
    CHECK(settings.canSwim);
    CHECK(!settings.canFly);
    CHECK(!settings.ignoreBaseRotation);
    CHECK(!settings.stayBasedInAir);
    CHECK(Near(settings.stayBasedInAirHeight, 1000.0));
    // canJump 거짓이면 점프를 시도할 수 없다.
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(1);
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.CanAttemptJump());
        CharacterMovementSettings changed = value.Settings();
        changed.canJump = false;
        CHECK(value.SetSettings(changed));
        CHECK(!value.CanAttemptJump());
    }));
}

// 35.7절(CM13a에서 미룬 경사): 30도 경사는 걸어 오르고, 걷기 각도를 20도로 낮추면 그 경사 앞에서
// 막힌다(IsWalkable — walkableFloorZ).
TEST(CharacterMovement_SlopeWalkableAngle) {
    constexpr double RampPitch = 30.0;
    constexpr int WalkFrames = 60;
    // 경사 윗면이 바닥(z 0)과 만나는 x다(중심 (390, 0, 17.32) 기준 — 아래 Box 인자).
    constexpr double RampStartX = 360.0;
    for (const bool walkable : {true, false}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        REQUIRE(!fixture
                     .Box<BlockActor>(Vec3d(400.0, 0.0, 0.0), Vec3d(300.0, 300.0, 20.0),
                                      ComponentMobility::Static, false,
                                      Rotator<double>(RampPitch, 0.0, 0.0))
                     .IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        if (!walkable) {
            CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
                CHECK(value.SetWalkableFloorAngle(20.0));
            }));
        }

        for (int frame = 0; frame < WalkFrames; ++frame) {
            Push(world, character, Vec3d(1.0, 0.0, 0.0));
            fixture.Frames(1);
        }

        const Vec3d at = LocationOf(world, character);
        CHECK(ModeOf(world, movement) == MovementMode::Walking);
        if (walkable) {
            // 경사 위: 높이는 (x − 시작) × tan 30 위에 서 있다.
            CHECK(at.x > RampStartX + 50.0);
            const double rise = (at.x - RampStartX) * math::Tan(math::DegreesToRadians(RampPitch));
            CHECK(at.z > StandHeight + rise - 10.0);
        } else {
            CHECK(at.x < RampStartX + 10.0);
            CHECK(at.z < StandHeight + 20.0);
        }
    }
}

} // namespace gameplay_character_movement_tests_file
