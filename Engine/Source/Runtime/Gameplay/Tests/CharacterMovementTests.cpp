#include <World/Navigation/AvoidanceManager.h>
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
#include <Gameplay/Components/SpectatorPawnMovement.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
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
#include <World/Movement/PathMoverComponent.generated.h>
#include <World/Movement/PathMoverComponent.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <World/Physics/RadialForceComponent.generated.h>
#include <World/Physics/RadialForceComponent.h>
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

// 물리 볼륨 hook 기록이다(볼륨이 파괴된 뒤에도 읽는다). order는 일어난 순서다(E 진입, L 이탈,
// 시험이 다는 physicsVolumeChanged 구독은 C).
struct VolumeHookRecord {
    static constexpr int32 MaxOrder = 16;

    void Note(char what) noexcept {
        if (orderCount < MaxOrder) {
            order[orderCount] = what;
            ++orderCount;
        }
    }

    bool OrderIs(const char* expected) const noexcept {
        int32 index = 0;
        for (; expected[index] != '\0'; ++index) {
            if (index >= orderCount || order[index] != expected[index]) {
                return false;
            }
        }

        return index == orderCount;
    }

    void Reset() noexcept {
        entered = 0;
        left = 0;
        orderCount = 0;
        lastActor = {};
    }

    int32 entered = 0;
    int32 left = 0;
    ObjectHandle lastActor;
    char order[MaxOrder] = {};
    int32 orderCount = 0;
};

// 진입·이탈 hook을 세는 물리 볼륨이다(UE ActorEnteredVolume·ActorLeavingVolume).
class CountingVolume final : public PhysicsVolume {
    ROCKS_NATIVE_TYPE(CountingVolume, PhysicsVolume, 0x5b2e9c4a7d13f068ull, 0xc61a8f3e02b7d495ull)

public:
    explicit CountingVolume(Allocator& allocator) noexcept : PhysicsVolume(allocator) {
    }

    void OnActorEnteredVolume(ObjectHandle actor) noexcept override {
        if (record != nullptr) {
            ++record->entered;
            record->lastActor = actor;
            record->Note('E');
        }
    }

    void OnActorLeavingVolume(ObjectHandle actor) noexcept override {
        if (record != nullptr) {
            ++record->left;
            record->lastActor = actor;
            record->Note('L');
        }
    }

    VolumeHookRecord* record = nullptr;
};

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<BlockActor>(types);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    auto rejecting = RegisterNativeClass<RejectBaseActor>(types);
    if (!rejecting) {
        return Result<void>::Failure(rejecting.Error());
    }

    auto counting = RegisterNativeClass<CountingVolume>(types);
    return counting ? Result<void>::Success() : Result<void>::Failure(counting.Error());
}

struct Fixture {
    // withAvoidance면 RVO 회피 관리자도 넣는다(Docs/Design/AiRuntime 10.9절).
    explicit Fixture(bool withPhysics, bool withAvoidance = false) noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        usize count = 0;
        if (withPhysics) {
            subsystems[count++] = PhysicsWorldSubsystem::Type();
        }

        if (withAvoidance) {
            subsystems[count++] = AvoidanceManager::Type();
        }

        if (count != 0) {
            game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, count);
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

    // Character를 at에 놓고 Controller(기본 AI Controller)가 조종하게 한다(Possess → Restart → 기본
    // 모드). AI Controller는 Tick마다 control rotation을 Pawn 방향·focus로 정하므로(UE와 같다),
    // control rotation을 직접 두는 시험은 기반 Controller를 쓴다.
    template <class ControllerType = AiController>
    bool SpawnCharacter(const Vec3d& at, ObjectHandle& character, ObjectHandle& movement) noexcept {
        World& world = Current();
        auto spawned = world.SpawnActor<Character>(
            SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
        auto ai = world.SpawnActor<ControllerType>();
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
    WorldSubsystemType subsystems[2];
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
    const double friction =
        CharacterMovementComponent::FluidFrictionScale * DefaultPhysicsVolumeFluidFriction;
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
    CHECK(Near(VelocityOf(world, movement).z, -DefaultPhysicsVolumeTerminalVelocity, 1.0e-6));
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

namespace {

// 마주 걷는 두 Character 장면(Docs/Design/AiRuntime 10.9절): x ±400에서 서로를 향해 걷는다.
constexpr double HeadOnStartX = 400.0;
constexpr int HeadOnFrames = 150;
// 이보다 작은 deltaTimeToPredict는 2D 이동이 0.01 cm 미만이라 피하지 않는다.
constexpr float TinyPrediction = 1.0e-6f;

struct HeadOnResult {
    double firstX = 0.0;
    double secondX = 0.0;
    double maxSide = 0.0;
    bool sawAvoidLock = false;
    // 회피 잠금 중 속도가 잠금 속도인 frame 수다.
    int lockHeldFrames = 0;
};

// configure(movement)로 두 이동을 고친 뒤 마주 걷는다.
template <class Configure>
HeadOnResult WalkHeadOn(Fixture& fixture, Configure&& configure) noexcept {
    HeadOnResult result;
    World& world = fixture.Current();
    ObjectHandle first;
    ObjectHandle firstMove;
    ObjectHandle second;
    ObjectHandle secondMove;
    if (fixture.Floor().IsNull() ||
        !fixture.SpawnCharacter(Vec3d(-HeadOnStartX, 0.0, StandHeight), first, firstMove) ||
        !fixture.SpawnCharacter(Vec3d(HeadOnStartX, 0.0, StandHeight), second, secondMove)) {
        return result;
    }

    CHECK(WithMovement(world, firstMove, configure));
    CHECK(WithMovement(world, secondMove, configure));
    fixture.Frames(2);
    for (int frame = 0; frame < HeadOnFrames; ++frame) {
        Push(world, first, Vec3d(1.0, 0.0, 0.0));
        Push(world, second, Vec3d(-1.0, 0.0, 0.0));
        fixture.Frames(1);
        result.maxSide = math::Max(result.maxSide, math::Abs(LocationOf(world, first).y));
        (void)WithMovement(world, firstMove, [&](CharacterMovementComponent& value) noexcept {
            const bool locked =
                value.AvoidanceLockTimer() > AvoidanceSettings::DefaultLockTimeAfterClean;
            result.sawAvoidLock = result.sawAvoidLock || locked;
            if (locked && NearVector(value.Velocity(), value.AvoidanceLockVelocity(), 1.0)) {
                ++result.lockHeldFrames;
            }
        });
    }

    result.firstX = LocationOf(world, first).x;
    result.secondX = LocationOf(world, second).x;
    return result;
}

} // namespace

// RVO 회피(Docs/Design/AiRuntime 10.9절 — UE CalcAvoidanceVelocity·UpdateDefaultAvoidance·
// SetAvoidanceEnabled): 회피를 켠 두 Character는 옆으로 비켜 서로 지나가고(회피 잠금이 걸린다),
// 회피가 없거나 무게 1이거나 예측 시간이 아주 짧으면(시간 인자가 frame dt가 아니라
// deltaTimeToPredict) 마주 막힌다. 끄면 자동 정리 관리자는 자료를 수명 동안 남기고, 자동 정리가
// 아니면 바로 지운다.
TEST(CharacterMovement_RvoAvoidance) {
    {
        Fixture fixture(true, true);
        REQUIRE(fixture.Start());
        const HeadOnResult passed =
            WalkHeadOn(fixture, [](CharacterMovementComponent& value) noexcept {
                value.SetAvoidanceEnabled(true);
            });
        CHECK(passed.firstX > passed.secondX);
        CHECK(passed.maxSide > 1.0);
        CHECK(passed.sawAvoidLock);
        CHECK(passed.lockHeldFrames > 1);
        AvoidanceManager* avoidance = fixture.Current().GetSubsystem<AvoidanceManager>();
        REQUIRE(avoidance != nullptr);
        CHECK(avoidance->ObjectCount() == 2u);
    }

    {
        Fixture fixture(true, true);
        REQUIRE(fixture.Start());
        const HeadOnResult blocked =
            WalkHeadOn(fixture, [](CharacterMovementComponent&) noexcept {});
        CHECK(blocked.firstX < blocked.secondX);
    }

    {
        Fixture fixture(true, true);
        REQUIRE(fixture.Start());
        const HeadOnResult heavy =
            WalkHeadOn(fixture, [](CharacterMovementComponent& value) noexcept {
                CharacterMovementSettings settings = value.Settings();
                settings.useRvoAvoidance = true;
                settings.avoidanceWeight = 1.0f;
                CHECK(value.SetSettings(settings));
            });
        CHECK(heavy.firstX < heavy.secondX);
        CHECK(!heavy.sawAvoidLock);
    }

    {
        // 서로 피할 그룹이 아니면 막힌다(그룹 bit가 관리자 거르기로 간다).
        Fixture fixture(true, true);
        REQUIRE(fixture.Start());
        const HeadOnResult apart =
            WalkHeadOn(fixture, [](CharacterMovementComponent& value) noexcept {
                value.SetAvoidanceGroupMask(NavAvoidanceMask::Group1);
                value.SetGroupsToAvoidMask(NavAvoidanceMask::Group2);
                value.SetAvoidanceEnabled(true);
            });
        CHECK(apart.firstX < apart.secondX);
    }

    {
        Fixture fixture(true, true);
        REQUIRE(fixture.Start());
        AvoidanceManager* avoidance = fixture.Current().GetSubsystem<AvoidanceManager>();
        REQUIRE(avoidance != nullptr);
        AvoidanceSettings tuning = avoidance->Settings();
        tuning.deltaTimeToPredict = TinyPrediction;
        REQUIRE(avoidance->SetSettings(tuning));
        const HeadOnResult shortSight =
            WalkHeadOn(fixture, [](CharacterMovementComponent& value) noexcept {
                value.SetAvoidanceEnabled(true);
            });
        CHECK(shortSight.firstX < shortSight.secondX);
    }

    {
        Fixture fixture(true, true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        AvoidanceManager* avoidance = world.GetSubsystem<AvoidanceManager>();
        REQUIRE(avoidance != nullptr);
        int32 uid = -1;
        CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
            value.SetAvoidanceEnabled(true);
            uid = value.RvoAvoidanceUid();
        }));
        REQUIRE(avoidance->AvoidanceObject(uid) != nullptr);
        CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
            value.SetAvoidanceEnabled(false);
            CHECK(value.RvoAvoidanceUid() == 0);
        }));
        CHECK(!avoidance->AvoidanceObject(uid)->ShouldBeIgnored());
        // 갱신 대상을 다시 정하면 옛 자료를 지우고 다시 등록한다 — 살아 있는 자료는 하나다(유령
        // 없음, 10.13절 — UE는 옛 id 자료가 수명 동안 남는다).
        auto liveObjects = [avoidance]() noexcept {
            usize live = 0;
            for (usize i = 0; i < avoidance->ObjectCount(); ++i) {
                const NavAvoidanceData* data = avoidance->AvoidanceObject(static_cast<int32>(i));
                live += data != nullptr && !data->ShouldBeIgnored() ? 1u : 0u;
            }

            return live;
        };
        CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
            value.SetAvoidanceEnabled(true);
        }));
        const usize liveBefore = liveObjects();
        CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
            CHECK(value.SetUpdatedComponent(value.UpdatedComponent()));
        }));
        CHECK(liveObjects() == liveBefore);
        CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
            value.SetAvoidanceEnabled(false);
        }));
        avoidance->SetAutoPurgeOutdatedObjects(false);
        CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
            value.SetAvoidanceEnabled(true);
            uid = value.RvoAvoidanceUid();
            value.SetAvoidanceEnabled(false);
        }));
        CHECK(avoidance->AvoidanceObject(uid)->ShouldBeIgnored());
    }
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

// --- 물리 볼륨·헤엄(35.14절 — CM13c) ---

namespace {

// 물 시험 볼륨의 유체 마찰이다(가라앉는 속도를 짧은 시험 안에서 줄인다).
constexpr double PoolFluidFriction = 3.0;

// 시험 볼륨 값이다(기본은 UE 기본 볼륨 값, 물 아님, 모든 채널 겹침).
struct VolumeDesc {
    Vec3d center;
    Vec3d halfExtent =
        Vec3d(PhysicsVolume::DefaultVolumeHalfExtent, PhysicsVolume::DefaultVolumeHalfExtent,
              PhysicsVolume::DefaultVolumeHalfExtent);
    bool water = false;
    int32 priority = 0;
    double terminalVelocity = DefaultPhysicsVolumeTerminalVelocity;
    double fluidFriction = DefaultPhysicsVolumeFluidFriction;
    bool physicsOnContact = false;
    VolumeHookRecord* record = nullptr;
    CollisionResponse worldDynamicResponse = CollisionResponse::Overlap;
    CollisionResponse pawnResponse = CollisionResponse::Overlap;
};

template <class VolumeType = PhysicsVolume>
ObjectHandle SpawnVolume(World& world, const VolumeDesc& desc) noexcept {
    auto spawned = world.SpawnActorDeferred<VolumeType>(
        SpawnParams::At(Transform(Quatd::Identity(), desc.center, Vec3d::One())));
    if (!spawned) {
        return {};
    }

    auto shape = world.With<VolumeType>(spawned.Value(), [&desc](VolumeType& volume) noexcept {
        volume.SetWaterVolume(desc.water);
        volume.SetPriority(desc.priority);
        CHECK(volume.SetTerminalVelocity(desc.terminalVelocity));
        CHECK(volume.SetFluidFriction(desc.fluidFriction));
        volume.SetPhysicsOnContact(desc.physicsOnContact);
        if constexpr (IsSameV<VolumeType, CountingVolume>) {
            volume.record = desc.record;
        }

        return volume.CollisionComponentHandle();
    });
    if (!shape || shape.Value().IsNull()) {
        return {};
    }

    // 시험 World에는 collision profile 표가 없어 OverlapAllDynamic 값을 직접 준다(질의만,
    // WorldDynamic, 모든 채널 겹침).
    CHECK(world.With<BoxComponent>(shape.Value(), [&desc](BoxComponent& box) noexcept {
        CHECK(box.SetCollisionEnabled(CollisionEnabled::QueryOnly));
        CHECK(box.SetCollisionObjectType(CollisionChannel::WorldDynamic));
        CHECK(box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap));
        CHECK(box.SetCollisionResponseToChannel(CollisionChannel::WorldDynamic,
                                                desc.worldDynamicResponse));
        CHECK(box.SetCollisionResponseToChannel(CollisionChannel::Pawn, desc.pawnResponse));
        CHECK(box.SetBoxExtent(desc.halfExtent));
    }));
    if (!world.FinishSpawning(spawned.Value())) {
        return {};
    }

    return spawned.Value();
}

// 캐릭터 capsule이 고른 물리 볼륨이다(null은 기본 볼륨).
ObjectHandle VolumeOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return {};
    }

    auto volume = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.PhysicsVolumeHandle(); });
    return volume ? volume.Value() : ObjectHandle{};
}

// frames 안에 mode가 되면 참이다(그 프레임에서 멈춘다).
bool FramesUntilMode(Fixture& fixture, ObjectHandle movement, MovementMode mode, int frames,
                     const Vec3d* push = nullptr, ObjectHandle character = {}) noexcept {
    World& world = fixture.Current();
    for (int frame = 0; frame < frames; ++frame) {
        if (push != nullptr) {
            Push(world, character, *push);
        }

        fixture.Frames(1);
        if (ModeOf(world, movement) == mode) {
            return true;
        }
    }

    return false;
}

} // namespace

// 35.14절: 겹친 볼륨은 priority가 큰 쪽, physicsOnContact가 거짓이면 원점이 안이어야, 참이면 닿기만
// 해도 고른다. 볼륨 밖은 기본 볼륨(null — UE 기본 값)이다.
TEST(CharacterMovement_VolumePriorityAndContact) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeDesc wide;
    wide.center = Vec3d(0.0, 0.0, 100.0);
    wide.halfExtent = Vec3d(400.0, 100.0, 300.0);
    wide.priority = 1;
    VolumeDesc narrow = wide;
    narrow.halfExtent = Vec3d(60.0, 100.0, 300.0);
    narrow.priority = 5;
    // 원점 규칙(x 850 – 950)과 닿기 규칙(y 500 – 700) 볼륨이다.
    VolumeDesc edge = wide;
    edge.center = Vec3d(900.0, 0.0, 100.0);
    edge.halfExtent = Vec3d(50.0, 100.0, 300.0);
    VolumeDesc contact = edge;
    contact.center = Vec3d(900.0, 600.0, 100.0);
    contact.physicsOnContact = true;
    const ObjectHandle wideVolume = SpawnVolume(world, wide);
    const ObjectHandle narrowVolume = SpawnVolume(world, narrow);
    REQUIRE(!SpawnVolume(world, edge).IsNull());
    const ObjectHandle contactVolume = SpawnVolume(world, contact);
    REQUIRE(!wideVolume.IsNull());
    REQUIRE(!narrowVolume.IsNull());
    REQUIRE(!contactVolume.IsNull());
    CHECK(world.PhysicsVolumes().Size() == 4);

    // 반지름 34 capsule이 x 950 면에 닿지만 원점은 밖이다(x 980).
    const Vec3d spots[] = {Vec3d(0.0, 0.0, StandHeight), Vec3d(250.0, 0.0, StandHeight),
                           Vec3d(600.0, 0.0, StandHeight), Vec3d(980.0, 0.0, StandHeight),
                           Vec3d(980.0, 600.0, StandHeight)};
    const ObjectHandle expected[] = {narrowVolume, wideVolume, ObjectHandle{}, ObjectHandle{},
                                     contactVolume};
    ObjectHandle characters[5];
    for (usize index = 0; index < 5; ++index) {
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(spots[index], characters[index], movement));
    }

    fixture.Frames(1);
    for (usize index = 0; index < 5; ++index) {
        CHECK(VolumeOf(world, characters[index]) == expected[index]);
    }

    const PhysicsVolumeProperties fallback = ResolvePhysicsVolume(world, ObjectHandle{});
    CHECK(fallback.priority == DefaultPhysicsVolumePriority);
    CHECK(Near(fallback.terminalVelocity, DefaultPhysicsVolumeTerminalVelocity));
    CHECK(Near(fallback.fluidFriction, DefaultPhysicsVolumeFluidFriction));
    CHECK(!fallback.waterVolume);
}

// 35.14절: 걸어 물에 들어가면 Swimming이고 볼륨 진입 hook·physicsVolumeChanged가 한 번 난다.
// 볼륨이 사라지면 기본 볼륨으로 돌아가고(이탈 hook·이벤트) 헤엄을 멈춰 떨어진다.
TEST(CharacterMovement_WalksIntoWaterAndVolumeRemoval) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeHookRecord hooks;
    VolumeDesc pool;
    pool.center = Vec3d(400.0, 0.0, 100.0);
    pool.halfExtent = Vec3d(150.0, 150.0, 300.0);
    pool.water = true;
    pool.record = &hooks;
    const ObjectHandle volume = SpawnVolume<CountingVolume>(world, pool);
    REQUIRE(!volume.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(1);
    REQUIRE(ModeOf(world, movement) == MovementMode::Walking);
    CHECK(VolumeOf(world, character).IsNull());

    struct ChangeRecord {
        int32 changes = 0;
        ObjectHandle last;
    } changes;
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root);
    CHECK(world.With<SceneComponent>(root.Value(), [&changes](SceneComponent& scene) noexcept {
        CHECK(scene.physicsVolumeChanged.TryAddLambda(
            [&changes](WeakObjectRef<Actor> newVolume) noexcept {
                ++changes.changes;
                changes.last = newVolume.Handle();
            }));
    }));

    const Vec3d forward(1.0, 0.0, 0.0);
    REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 90, &forward, character));
    CHECK(VolumeOf(world, character) == volume);
    CHECK(changes.changes == 1);
    CHECK(changes.last == volume);
    CHECK(hooks.entered == 1);
    CHECK(hooks.left == 0);
    CHECK(hooks.lastActor == character);
    // 원점이 x 250을 막 넘었다.
    CHECK(LocationOf(world, character).x > 250.0);
    CHECK(LocationOf(world, character).x < 300.0);

    REQUIRE(world.DestroyActor(volume));
    fixture.Frames(1);
    CHECK(world.PhysicsVolumes().Size() == 0);
    CHECK(VolumeOf(world, character).IsNull());
    CHECK(changes.changes == 2);
    CHECK(changes.last.IsNull());
    CHECK(hooks.left == 1);
    CHECK(ModeOf(world, movement) != MovementMode::Swimming);
}

// 35.14절: 물이 아닌 볼륨의 종단 속도(1000)에서 낙하가 멈추고, 날기 감속에 볼륨 유체 마찰(2.0 →
// 0.5 × 2.0)이 쓰인다(35.7절 손계산과 같은 식).
TEST(CharacterMovement_VolumeTerminalVelocityAndFluidFriction) {
    constexpr double VolumeTerminal = 1000.0;
    constexpr double VolumeFluidFriction = 2.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    VolumeDesc air;
    air.center = Vec3d(0.0, 0.0, 5000.0);
    air.halfExtent = Vec3d(1000.0, 1000.0, 5000.0);
    air.terminalVelocity = VolumeTerminal;
    air.fluidFriction = VolumeFluidFriction;
    const ObjectHandle volume = SpawnVolume(world, air);
    REQUIRE(!volume.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 8000.0), character, movement));
    fixture.Frames(1);
    REQUIRE(VolumeOf(world, character) == volume);
    REQUIRE(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetVelocity(Vec3d(0.0, 0.0, -5000.0)));
    }));
    fixture.Frames(1);
    CHECK(Near(VelocityOf(world, movement).z, -VolumeTerminal, 1.0e-6));

    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Flying);
        CHECK(value.SetVelocity(Vec3d(600.0, 0.0, 0.0)));
    }));
    fixture.Frames(1);
    const double friction = CharacterMovementComponent::FluidFrictionScale * VolumeFluidFriction;
    const double braked =
        600.0 * (1.0 - friction * 2.0 * FrameSeconds) * (1.0 - friction * FrameSeconds);
    CHECK(NearVector(VelocityOf(world, movement), Vec3d(braked, 0.0, 0.0), 1.0e-6));
}

// 35.14절: 떨어져 물에 들어가면 Swimming이다. 다 잠기면 buoyancy 1은 중력을 지워 멈춰 뜨고,
// buoyancy 0은 마찰과 맞서는 속도로 가라앉는다.
TEST(CharacterMovement_FallsIntoWaterAndBuoyancy) {
    // 떠 있음: 30 프레임 동안 속도·위치가 거의 그대로다.
    constexpr double FloatSpeedTolerance = 5.0;
    constexpr double FloatDriftTolerance = 3.0;
    // 가라앉음: 제동 마찰(×2)과 유체 마찰이 중력과 맞서는 속도(약 980 / (1.5 × 3) ≈ 218)에
    // 가깝다.
    constexpr double MinSinkSpeed = 150.0;
    constexpr double MinSunkDistance = 50.0;
    for (const bool floats : {true, false}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        VolumeDesc pool;
        pool.center = Vec3d(0.0, 0.0, -5000.0);
        pool.halfExtent = Vec3d(1000.0, 1000.0, 5000.0);
        pool.water = true;
        pool.fluidFriction = PoolFluidFriction;
        REQUIRE(!SpawnVolume(world, pool).IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 400.0), character, movement));
        if (!floats) {
            CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
                CharacterMovementSettings settings = value.Settings();
                settings.buoyancy = 0.0;
                CHECK(value.SetSettings(settings));
            }));
        }

        REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 120));
        CHECK(LocationOf(world, character).z < 0.0);
        constexpr int SettleFrames = 300;
        fixture.Frames(SettleFrames);
        REQUIRE(ModeOf(world, movement) == MovementMode::Swimming);
        double depth = 0.0;
        CHECK(WithMovement(world, movement, [&depth](CharacterMovementComponent& value) noexcept {
            depth = value.ImmersionDepth();
        }));
        CHECK(Near(depth, 1.0));
        const double settledZ = LocationOf(world, character).z;
        constexpr int WatchFrames = 30;
        fixture.Frames(WatchFrames);
        const double sinkSpeed = -VelocityOf(world, movement).z;
        const double sunk = settledZ - LocationOf(world, character).z;
        if (floats) {
            CHECK(math::Abs(sinkSpeed) < FloatSpeedTolerance);
            CHECK(math::Abs(sunk) < FloatDriftTolerance);
        } else {
            CHECK(sinkSpeed > MinSinkSpeed);
            CHECK(sunk > MinSunkDistance);
        }
    }
}

// 35.14절: 물에서 위로 launch하면 Falling으로 물을 벗어나고(기본 볼륨), 다시 떨어져 들어오면
// Swimming이다.
TEST(CharacterMovement_LaunchedOutOfWaterFallsBackIn) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    VolumeDesc pool;
    pool.center = Vec3d(0.0, 0.0, -500.0);
    pool.halfExtent = Vec3d(1000.0, 1000.0, 500.0);
    pool.water = true;
    pool.fluidFriction = PoolFluidFriction;
    const ObjectHandle volume = SpawnVolume(world, pool);
    REQUIRE(!volume.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, -300.0), character, movement));
    REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 10));
    CHECK(VolumeOf(world, character) == volume);

    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        value.LaunchCharacter(Vec3d(0.0, 0.0, 1500.0), true, true);
    }));
    bool leftWater = false;
    for (int frame = 0; frame < 60 && !leftWater; ++frame) {
        fixture.Frames(1);
        leftWater = LocationOf(world, character).z > 100.0;
    }

    REQUIRE(leftWater);
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(VolumeOf(world, character).IsNull());
    REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 180));
    CHECK(VolumeOf(world, character) == volume);
    CHECK(LocationOf(world, character).z < 0.0);
}

// 35.14절: 얕은 물(윗면 z 100)에 선 캐릭터의 잠긴 비율은 capsule 위에서 아래로 그은 선분이 물에
// 들어가는 비율이다(1 − time). canSwim이 거짓이면 물에 걸어 들어가도 걷는다.
TEST(CharacterMovement_ImmersionDepthAndCannotSwim) {
    constexpr double WaterTop = 100.0;
    {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        VolumeDesc pool;
        pool.center = Vec3d(0.0, 0.0, 0.0);
        pool.halfExtent = Vec3d(300.0, 300.0, WaterTop);
        pool.water = true;
        REQUIRE(!SpawnVolume(world, pool).IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 10));
        fixture.Frames(30);
        const double halfHeight = Character::DefaultCapsuleHalfHeight;
        const double bottom = LocationOf(world, character).z - halfHeight;
        const double expected = (WaterTop - bottom) / (2.0 * halfHeight);
        double depth = 0.0;
        CHECK(WithMovement(world, movement, [&depth](CharacterMovementComponent& value) noexcept {
            depth = value.ImmersionDepth();
        }));
        CHECK(expected > 0.3);
        CHECK(expected < 0.9);
        CHECK(Near(depth, expected, 1.0e-6));
    }

    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeDesc pool;
    pool.center = Vec3d(400.0, 0.0, 100.0);
    pool.halfExtent = Vec3d(150.0, 150.0, 300.0);
    pool.water = true;
    const ObjectHandle volume = SpawnVolume(world, pool);
    REQUIRE(!volume.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings settings = value.Settings();
        settings.canSwim = false;
        CHECK(value.SetSettings(settings));
    }));
    const Vec3d forward(1.0, 0.0, 0.0);
    CHECK(!FramesUntilMode(fixture, movement, MovementMode::Swimming, 60, &forward, character));
    CHECK(VolumeOf(world, character) == volume);
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
}

namespace {

// 캐릭터 root capsule handle이다.
ObjectHandle CapsuleOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

} // namespace

// 35.14절: 볼륨을 옮겨 가면 옛 볼륨 이탈 hook → physicsVolumeChanged(값은 아직 옛 볼륨) → 값 →
// 새 볼륨 진입 hook 순서다(UE SetPhysicsVolume).
TEST(CharacterMovement_VolumeChangeOrder) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeHookRecord hooks;
    VolumeDesc first;
    first.center = Vec3d(0.0, 0.0, 100.0);
    first.halfExtent = Vec3d(150.0, 150.0, 300.0);
    first.record = &hooks;
    VolumeDesc second = first;
    second.center = Vec3d(300.0, 0.0, 100.0);
    const ObjectHandle firstVolume = SpawnVolume<CountingVolume>(world, first);
    const ObjectHandle secondVolume = SpawnVolume<CountingVolume>(world, second);
    REQUIRE(!firstVolume.IsNull());
    REQUIRE(!secondVolume.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(1);
    REQUIRE(VolumeOf(world, character) == firstVolume);
    CHECK(hooks.OrderIs("E"));
    hooks.Reset();

    const ObjectHandle capsule = CapsuleOf(world, character);
    struct EventRecord {
        VolumeHookRecord* hooks = nullptr;
        World* world = nullptr;
        ObjectHandle capsule;
        ObjectHandle valueDuringEvent;
        ObjectHandle newVolume;
    } seen{&hooks, &world, capsule, {}, {}};
    CHECK(world.With<SceneComponent>(capsule, [&seen](SceneComponent& scene) noexcept {
        CHECK(scene.physicsVolumeChanged.TryAddLambda(
            [&seen](WeakObjectRef<Actor> newVolume) noexcept {
                seen.hooks->Note('C');
                seen.newVolume = newVolume.Handle();
                (void)seen.world->With<SceneComponent>(
                    seen.capsule, [&seen](SceneComponent& value) noexcept {
                        seen.valueDuringEvent = value.PhysicsVolumeHandle();
                    });
            }));
    }));

    const Vec3d forward(1.0, 0.0, 0.0);
    constexpr int CrossFrames = 90;
    bool crossed = false;
    for (int frame = 0; frame < CrossFrames && !crossed; ++frame) {
        Push(world, character, forward);
        fixture.Frames(1);
        crossed = VolumeOf(world, character) == secondVolume;
    }

    REQUIRE(crossed);
    CHECK(hooks.OrderIs("LCE"));
    CHECK(hooks.lastActor == character);
    CHECK(seen.newVolume == secondVolume);
    CHECK(seen.valueDuringEvent == firstVolume);
}

// 35.14절: 갱신 대상을 떼면 옛 대상의 추적이 꺼지고 기본 볼륨으로 떠난다. 다시 걸면 고른다.
// componentShouldUpdatePhysicsVolume이 거짓이면 새 대상도 기본 볼륨이다(UE MC:84–91). 이동
// 컴포넌트 종류마다 UE 생성자 기본값이다.
TEST(CharacterMovement_UpdatedComponentVolumeRegistration) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeHookRecord hooks;
    VolumeDesc area;
    area.center = Vec3d(0.0, 0.0, 100.0);
    area.halfExtent = Vec3d(300.0, 300.0, 300.0);
    area.record = &hooks;
    const ObjectHandle volume = SpawnVolume<CountingVolume>(world, area);
    REQUIRE(!volume.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(1);
    REQUIRE(VolumeOf(world, character) == volume);
    const ObjectHandle capsule = CapsuleOf(world, character);
    auto tracking = [&world, capsule]() noexcept {
        auto value = world.With<SceneComponent>(capsule, [](SceneComponent& scene) noexcept {
            return scene.ShouldUpdatePhysicsVolume();
        });
        return value && value.Value();
    };
    CHECK(tracking());
    hooks.Reset();

    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.ComponentShouldUpdatePhysicsVolume());
        CHECK(value.SetUpdatedComponent({}));
    }));
    CHECK(!tracking());
    CHECK(VolumeOf(world, character).IsNull());
    CHECK(hooks.OrderIs("L"));

    CHECK(WithMovement(world, movement, [capsule](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetUpdatedComponent(capsule));
    }));
    CHECK(tracking());
    CHECK(VolumeOf(world, character) == volume);
    CHECK(hooks.OrderIs("LE"));

    CHECK(WithMovement(world, movement, [capsule](CharacterMovementComponent& value) noexcept {
        value.SetComponentShouldUpdatePhysicsVolume(false);
        CHECK(value.SetUpdatedComponent(capsule));
    }));
    CHECK(!tracking());
    CHECK(VolumeOf(world, character).IsNull());
    CHECK(hooks.OrderIs("LEL"));
    // 추적이 꺼져 움직여도 다시 고르지 않는다.
    const Vec3d forward(1.0, 0.0, 0.0);
    for (int frame = 0; frame < 10; ++frame) {
        Push(world, character, forward);
        fixture.Frames(1);
    }

    CHECK(VolumeOf(world, character).IsNull());

    // UE 생성자 기본값: Rotating·InterpTo(PathMover)는 자동 등록 거짓, Nav 계열은 추적 참,
    // Spectator는 추적 거짓.
    auto holder = world.SpawnActorDeferred<BlockActor>();
    REQUIRE(holder);
    auto rotating = world.AddComponent<RotatingMovementComponent>(holder.Value());
    auto mover = world.AddComponent<PathMoverComponent>(holder.Value());
    auto floating = world.AddComponent<FloatingPawnMovement>(holder.Value());
    auto spectator = world.AddComponent<SpectatorPawnMovement>(holder.Value());
    REQUIRE(rotating && mover && floating && spectator);
    struct Expected {
        ObjectHandle component;
        bool autoRegister;
        bool componentShould;
    };
    const Expected expected[] = {{rotating.Value(), false, false},
                                 {mover.Value(), false, false},
                                 {floating.Value(), true, true},
                                 {spectator.Value(), true, false}};
    for (const Expected& entry : expected) {
        CHECK(world.With<MovementComponent>(
            entry.component, [&entry](MovementComponent& value) noexcept {
                CHECK(value.AutoRegistersPhysicsVolumeUpdates() == entry.autoRegister);
                CHECK(value.ComponentShouldUpdatePhysicsVolume() == entry.componentShould);
            }));
    }
}

// 35.14절: 고르기 경로. Primitive가 아닌 컴포넌트는 WorldDynamic 반지름 0 구 질의와 같은
// 판정(볼륨의 WorldDynamic 응답이 Overlap이어야), overlap 이벤트를 내는 capsule은 겹침 장부(Pawn과
// 겹치는 볼륨), 이벤트가 꺼진 capsule은 자기 object type 채널 질의(응답은 자기 응답 묶음 — UE 5.8
// ComponentOverlapMultiByChannel의 BodyInstance::GetResponseToChannels, 물리 모듈 개정 76)다.
TEST(CharacterMovement_VolumeSelectionPaths) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeDesc plain;
    plain.center = Vec3d(0.0, 0.0, 100.0);
    plain.halfExtent = Vec3d(300.0, 300.0, 300.0);
    plain.priority = 1;
    VolumeDesc pawnOnly = plain;
    pawnOnly.priority = 5;
    pawnOnly.worldDynamicResponse = CollisionResponse::Ignore;
    VolumeDesc dynamicOnly = plain;
    dynamicOnly.priority = 9;
    dynamicOnly.pawnResponse = CollisionResponse::Ignore;
    const ObjectHandle plainVolume = SpawnVolume(world, plain);
    const ObjectHandle pawnVolume = SpawnVolume(world, pawnOnly);
    const ObjectHandle dynamicVolume = SpawnVolume(world, dynamicOnly);
    REQUIRE(!plainVolume.IsNull());
    REQUIRE(!pawnVolume.IsNull());
    REQUIRE(!dynamicVolume.IsNull());

    // Primitive가 아닌 컴포넌트: WorldDynamic을 무시하는 볼륨은 빠지고 priority 9가 이긴다.
    auto holder = world.SpawnActorDeferred<BlockActor>();
    REQUIRE(holder);
    auto marker = world.AddComponent<SceneComponent>(holder.Value());
    REQUIRE(marker);
    CHECK(world.With<SceneComponent>(marker.Value(), [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(0.0, 0.0, 100.0)));
        scene.SetShouldUpdatePhysicsVolume(true);
    }));
    REQUIRE(world.FinishSpawning(holder.Value()));
    // Actor 시작(다음 프레임 시작)의 overlap 갱신이 고른다.
    fixture.Frames(1);
    auto markerVolume = [&world, &marker]() noexcept {
        auto value = world.With<SceneComponent>(marker.Value(), [](SceneComponent& scene) noexcept {
            return scene.PhysicsVolumeHandle();
        });
        return value ? value.Value() : ObjectHandle{};
    };
    CHECK(markerVolume() == dynamicVolume);
    // 옮기면(transform setter → overlap 갱신) 볼륨 밖이라 기본 볼륨이다.
    CHECK(world.With<SceneComponent>(marker.Value(), [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(2000.0, 0.0, 100.0)));
    }));
    CHECK(markerVolume().IsNull());

    // 겹침 장부: Pawn을 무시하는 볼륨은 장부에 없어 priority 5가 이긴다.
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    // 시험 World에는 profile 표가 없어 capsule object type이 기본값이다. UE Pawn profile처럼 준다.
    const ObjectHandle capsule = CapsuleOf(world, character);
    CHECK(world.With<PrimitiveComponent>(capsule, [](PrimitiveComponent& primitive) noexcept {
        CHECK(primitive.SetCollisionObjectType(CollisionChannel::Pawn));
    }));
    fixture.Frames(1);
    CHECK(VolumeOf(world, character) == pawnVolume);

    // 채널 질의: Pawn 채널로 찾아 Pawn을 무시하는 볼륨은 빠진다.
    CHECK(world.With<PrimitiveComponent>(capsule, [](PrimitiveComponent& primitive) noexcept {
        primitive.SetGenerateOverlapEvents(false);
        primitive.UpdatePhysicsVolume(true);
    }));
    CHECK(VolumeOf(world, character) == pawnVolume);
    CHECK(world.With<PhysicsVolume>(pawnVolume,
                                    [](PhysicsVolume& volume) noexcept { volume.SetPriority(0); }));
    CHECK(world.With<PrimitiveComponent>(capsule, [](PrimitiveComponent& primitive) noexcept {
        primitive.UpdatePhysicsVolume(true);
    }));
    CHECK(VolumeOf(world, character) == plainVolume);
    // capsule이 볼륨 object type(WorldDynamic)을 무시하면(자기 응답) 찾지 않아 기본 볼륨이다.
    CHECK(world.With<PrimitiveComponent>(capsule, [](PrimitiveComponent& primitive) noexcept {
        CHECK(primitive.SetCollisionResponseToChannel(CollisionChannel::WorldDynamic,
                                                      CollisionResponse::Ignore));
        primitive.UpdatePhysicsVolume(true);
    }));
    CHECK(VolumeOf(world, character).IsNull());
}

// 35.14절 오류: 볼륨 값 setter는 비유한 값을 받지 않고(값 그대로), SetPhysicsVolume은 볼륨이 아닌
// handle을 받지 않는다(지금 볼륨 그대로).
TEST(CharacterMovement_VolumeErrors) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    VolumeDesc area;
    area.center = Vec3d(0.0, 0.0, 100.0);
    area.halfExtent = Vec3d(300.0, 300.0, 300.0);
    const ObjectHandle volume = SpawnVolume(world, area);
    REQUIRE(!volume.IsNull());
    const double notANumber = nan("");
    const double infinity = HUGE_VAL;
    CHECK(world.With<PhysicsVolume>(volume, [&](PhysicsVolume& value) noexcept {
        auto terminal = value.SetTerminalVelocity(notANumber);
        CHECK(!terminal && terminal.Error() == ErrorCode::InvalidArgument);
        auto friction = value.SetFluidFriction(infinity);
        CHECK(!friction && friction.Error() == ErrorCode::InvalidArgument);
        CHECK(Near(value.TerminalVelocity(), DefaultPhysicsVolumeTerminalVelocity));
        CHECK(Near(value.FluidFriction(), DefaultPhysicsVolumeFluidFriction));
    }));

    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(1);
    REQUIRE(VolumeOf(world, character) == volume);
    const ObjectHandle capsule = CapsuleOf(world, character);
    CHECK(world.With<SceneComponent>(capsule, [character](SceneComponent& scene) noexcept {
        auto rejected = scene.SetPhysicsVolume(character, true);
        CHECK(!rejected);
    }));
    CHECK(VolumeOf(world, character) == volume);
}

// --- CM13c 둘째 묶음(35.14절 끝): 낙하·착지 시험 빈틈 ---

namespace {

// 가장자리 시험 바닥이다: 윗면 z 0, 가장자리 x 0(x < 0 쪽만 있다).
constexpr double LedgeEdgeX = 0.0;
constexpr double LedgePlatformHalf = 500.0;
// capsule 중심이 가장자리 밖으로 나간 거리(cm)다. 반지름 34 capsule이 14 cm 걸친다.
constexpr double PerchOffset = 20.0;
// 이 문턱이면 perch 반지름이 34 − 20 = 14 cm라 중심 거리 20을 덮지 못한다.
constexpr double PerchThreshold = 20.0;

ObjectHandle LedgePlatform(Fixture& fixture) noexcept {
    return fixture.Block(Vec3d(LedgeEdgeX - LedgePlatformHalf, 0.0, -FloorHalfThickness),
                         Vec3d(LedgePlatformHalf, LedgePlatformHalf, FloorHalfThickness));
}

void SetPerchThreshold(World& world, ObjectHandle movement, double threshold) noexcept {
    CHECK(WithMovement(world, movement, [threshold](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings settings = value.Settings();
        settings.perchRadiusThreshold = threshold;
        CHECK(value.SetSettings(settings));
    }));
}

} // namespace

// 35.6절 perch: 중심이 가장자리 밖 20 cm에 선 capsule은 perch 문턱 0(UE 기본)이면 걸친 반구로
// 서 있고, 문턱 20이면 perch 반지름(14)이 가장자리를 덮지 못해 떨어진다. 위에서 떨어져 같은 자리에
// 닿아도 같다(착지 perch — IsValidLandingSpot). 가장자리 밖 30 cm 아래에 낮은 바닥이 있으면 perch
// 질의(maxFloorDist + perchAdditionalHeight 안)가 그 바닥을 찾아 문턱 20이어도 턱 높이에 선다(UE
// ComputePerchResult).
TEST(CharacterMovement_PerchOnLedge) {
    // 200 cm 낙하(약 0.64초)와 가장자리 밖 낙하가 끝날 만큼이다.
    constexpr int SettleFrames = 90;
    constexpr double LowerFloorDrop = 30.0;
    for (const bool perch : {false, true}) {
        for (const bool dropped : {false, true}) {
            Fixture fixture(true);
            REQUIRE(fixture.Start());
            World& world = fixture.Current();
            REQUIRE(!LedgePlatform(fixture).IsNull());
            const double startZ = dropped ? StandHeight + 200.0 : StandHeight;
            ObjectHandle character;
            ObjectHandle movement;
            REQUIRE(fixture.SpawnCharacter(Vec3d(LedgeEdgeX + PerchOffset, 0.0, startZ), character,
                                           movement));
            SetPerchThreshold(world, movement, perch ? PerchThreshold : 0.0);
            fixture.Frames(SettleFrames);
            const Vec3d at = LocationOf(world, character);
            if (perch) {
                CHECK(ModeOf(world, movement) == MovementMode::Falling);
                CHECK(at.z < 0.0);
            } else {
                CHECK(ModeOf(world, movement) == MovementMode::Walking);
                CHECK(Near(at.x, LedgeEdgeX + PerchOffset, 1.0e-6));
                CHECK(at.z > 0.0);
            }
        }
    }

    // perch 성공: 낮은 바닥(윗면 −30)이 perch capsule 질의 안이라 떨어지지 않고 반구가 가장자리에
    // 걸친 채 선다 — 중심은 평평한 바닥보다 r − √(r² − d²)(약 6.5 cm) 낮다.
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!LedgePlatform(fixture).IsNull());
    REQUIRE(!fixture
                 .Block(Vec3d(LedgeEdgeX + LedgePlatformHalf, 0.0,
                              -LowerFloorDrop - FloorHalfThickness),
                        Vec3d(LedgePlatformHalf, LedgePlatformHalf, FloorHalfThickness))
                 .IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(LedgeEdgeX + PerchOffset, 0.0, StandHeight), character,
                                   movement));
    SetPerchThreshold(world, movement, PerchThreshold);
    fixture.Frames(SettleFrames);
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    CHECK(Near(LocationOf(world, character).x, LedgeEdgeX + PerchOffset, 1.0e-6));
    const double radius = Character::DefaultCapsuleRadius;
    const double edgeSag = radius - math::Sqrt(radius * radius - PerchOffset * PerchOffset);
    CHECK(Near(LocationOf(world, character).z, StandHeight - edgeSag, HeightTolerance));
}

// 35.7절: 떨어지며 벽에 부딪히면 벽을 따라 미끄러진다 — 벽 법선 쪽 속도는 사라지고 벽을 따르는
// 속도(y)와 낙하(평균 속도 적분이라 정확히 ½gt²)는 그대로다.
TEST(CharacterMovement_FallingSlidesAlongWall) {
    constexpr double WallFaceX = 100.0;
    constexpr double SideSpeed = 300.0;
    constexpr int SlideFrames = 30;
    constexpr double StartZ = 2000.0;
    // 벽 앞에 멈춘 capsule 중심의 x 허용(cm) — sweep 접촉 여유와 침투 되물림(약 0.9).
    constexpr double ContactSlack = 1.0;
    constexpr double KinematicTolerance = 1.0e-3;
    // 벽에 닿는 프레임의 sweep 되물림이 낙하 방향 성분도 조금 되돌린다(약 0.07 cm).
    constexpr double PullbackTolerance = 0.1;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(
        !fixture.Block(Vec3d(WallFaceX + 50.0, 0.0, 0.0), Vec3d(50.0, 5000.0, 5000.0)).IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StartZ), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Falling);
        CHECK(value.SetVelocity(Vec3d(600.0, SideSpeed, 0.0)));
    }));
    fixture.Frames(SlideFrames);
    REQUIRE(ModeOf(world, movement) == MovementMode::Falling);
    const Vec3d at = LocationOf(world, character);
    const double radius = Character::DefaultCapsuleRadius;
    CHECK(Near(at.x, WallFaceX - radius, ContactSlack));
    const double seconds = SlideFrames * FrameSeconds;
    // 벽에 닿기 전후 모두 y 속도는 그대로다(공중 제동 0, 입력 없음).
    const Vec3d velocity = VelocityOf(world, movement);
    CHECK(Near(velocity.y, SideSpeed, KinematicTolerance));
    CHECK(Near(at.y, SideSpeed * seconds, KinematicTolerance));
    CHECK(math::Abs(velocity.x) < 1.0);
    CHECK(Near(velocity.z, GravityZ * seconds, KinematicTolerance));
    CHECK(Near(at.z, StartZ + 0.5 * GravityZ * seconds * seconds, PullbackTolerance));
}

// 35.7절 slope boosting·도랑: 떨어지며 못 서는 경사(60°)에 부딪혀도 경사를 타고 올라가지 않는다(UE
// HandleSlopeBoosting). 마주 보는 두 경사 사이(도랑)에 떨어지면 끼어 멈춘다(착지 처리 — 높이가 더
// 오르지 않는다).
TEST(CharacterMovement_SlopeBoostingAndDitch) {
    constexpr double SlopePitch = 30.0;
    constexpr int WatchFrames = 120;
    // 한 프레임 높이 증가 허용(cm) — 착지 뒤 바닥 거리 맞춤(1.9 – 2.4)보다 작다.
    constexpr double RiseTolerance = 1.0e-3;
    {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        // -x 쪽 면 법선이 (−cos 30, 0, sin 30)인 상자다(면 기울기 60°).
        REQUIRE(!fixture
                     .Box<BlockActor>(Vec3d(300.0, 0.0, 0.0), Vec3d(100.0, 500.0, 500.0),
                                      ComponentMobility::Static, false,
                                      Rotator<double>(-SlopePitch, 0.0, 0.0))
                     .IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, 200.0), character, movement));
        CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
            value.SetMovementMode(MovementMode::Falling);
            CHECK(value.SetVelocity(Vec3d(800.0, 0.0, 0.0)));
        }));
        double previousZ = LocationOf(world, character).z;
        bool rose = false;
        bool slowed = false;
        for (int frame = 0; frame < WatchFrames; ++frame) {
            fixture.Frames(1);
            const double z = LocationOf(world, character).z;
            rose = rose || z > previousZ + RiseTolerance;
            previousZ = z;
            // 경사에 닿으면 +x 속도가 줄어든다(닿지 않으면 800 그대로).
            slowed = slowed || VelocityOf(world, movement).x < 700.0;
        }

        CHECK(slowed);
        CHECK(!rose);
    }

    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture
                 .Box<BlockActor>(Vec3d(-200.0, 0.0, 0.0), Vec3d(100.0, 500.0, 500.0),
                                  ComponentMobility::Static, false,
                                  Rotator<double>(SlopePitch, 0.0, 0.0))
                 .IsNull());
    REQUIRE(!fixture
                 .Box<BlockActor>(Vec3d(200.0, 0.0, 0.0), Vec3d(100.0, 500.0, 500.0),
                                  ComponentMobility::Static, false,
                                  Rotator<double>(-SlopePitch, 0.0, 0.0))
                 .IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(5.0, 0.0, 400.0), character, movement));
    ModeRecord record;
    REQUIRE(Watch(world, character, &record));
    fixture.Frames(WatchFrames);
    const Vec3d settled = LocationOf(world, character);
    // 두 면(수직에서 30°)은 z ≈ −146.4에서 만난다. 반지름 34 구가 양쪽에 닿으면 구 중심은 꼭짓점
    // 위 34 / sin 30 = 68(z ≈ −78.4), capsule 중심은 그 위 반 높이 − 반지름(54) — z ≈ −24.4다.
    constexpr double DitchCenterZ = -24.4;
    constexpr double DitchTolerance = 3.0;
    CHECK(Near(settled.z, DitchCenterZ, DitchTolerance));
    CHECK(math::Abs(settled.x) < 1.0);
    // 도랑은 착지로 처리한다(UE PhysFalling bDitch → ProcessLanded).
    CHECK(record.landed > 0);
    constexpr int StillFrames = 30;
    double previousZ = settled.z;
    bool rose = false;
    for (int frame = 0; frame < StillFrames; ++frame) {
        fixture.Frames(1);
        const double z = LocationOf(world, character).z;
        rose = rose || z > previousZ + RiseTolerance;
        previousZ = z;
    }

    CHECK(!rose);
    CHECK(NearVector(LocationOf(world, character), settled, 0.5));
}

// 35.7절: applyGravityWhileJumping이 거짓이면 점프 hold 동안 중력을 빼지 않아 위 속도가 정확히
// jumpZVelocity다(UE NewFallVelocity — JumpForceTimeRemaining).
TEST(CharacterMovement_NoGravityWhileJumpHeld) {
    constexpr double HoldSeconds = 0.3;
    constexpr int HeldFrames = 10;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings settings = value.Settings();
        settings.applyGravityWhileJumping = false;
        CHECK(value.SetSettings(settings));
    }));
    fixture.Frames(2);
    CHECK(world.With<Character>(character, [](Character& value) noexcept {
        CHECK(value.SetJumpMaxHoldTime(HoldSeconds));
        value.Jump();
    }));
    fixture.Frames(HeldFrames);
    double jumpZ = 0.0;
    CHECK(WithMovement(world, movement, [&jumpZ](CharacterMovementComponent& value) noexcept {
        jumpZ = value.Settings().jumpZVelocity;
    }));
    CHECK(Near(VelocityOf(world, movement).z, jumpZ, 1.0e-6));
    // hold가 끝나면(0.3초 = 18 프레임) 중력이 다시 붙는다: 남은 12 프레임만큼 빠진다.
    constexpr int AfterHoldFrames = 20;
    fixture.Frames(AfterHoldFrames);
    const double gravitySeconds = (HeldFrames + AfterHoldFrames) * FrameSeconds - HoldSeconds;
    CHECK(Near(VelocityOf(world, movement).z, jumpZ + GravityZ * gravitySeconds, 1.0e-3));
}

// 35.12절: stayBasedInAir면 base에서 뛰어도 stayBasedInAirHeight 안이면 base를 유지하고, 그
// 높이를 넘으면 푼다(UE — 바닥을 그 높이까지 다시 잰다). 거짓이면 뛰는 순간 base가 풀린다(위
// CharacterMovement_JumpFromPlatformImpartsVelocity).
TEST(CharacterMovement_StayBasedInAir) {
    // 5 프레임 뒤 높이는 약 33 cm라 10 cm 높이 제한을 넘는다.
    constexpr double LowStayHeight = 10.0;
    enum class Case {
        NotStaying,
        Staying,
        StayingTooHigh
    };
    for (const Case which : {Case::NotStaying, Case::Staying, Case::StayingTooHigh}) {
        const bool stay = which != Case::NotStaying;
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        const ObjectHandle platform = fixture.Box<BlockActor>(
            Vec3d(0.0, 0.0, -50.0), Vec3d(1000.0, 1000.0, 50.0), ComponentMobility::Movable, false);
        REQUIRE(!platform.IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        CHECK(WithMovement(world, movement,
                           [stay, which](CharacterMovementComponent& value) noexcept {
                               CharacterMovementSettings settings = value.Settings();
                               settings.stayBasedInAir = stay;
                               if (which == Case::StayingTooHigh) {
                                   settings.stayBasedInAirHeight = LowStayHeight;
                               }

                               CHECK(value.SetSettings(settings));
                           }));
        fixture.Frames(2);
        REQUIRE(BaseOf(world, movement) == platform);
        CHECK(world.With<Character>(character, [](Character& value) noexcept { value.Jump(); }));
        constexpr int AirFrames = 5;
        fixture.Frames(AirFrames);
        REQUIRE(ModeOf(world, movement) == MovementMode::Falling);
        CHECK(BaseOf(world, movement) == (which == Case::Staying ? platform : ObjectHandle{}));
    }
}

// --- CM13c 둘째 묶음(35.14절 끝): 제동·회전·끼임·대상 교체·물리 힘 ---

namespace {

ObjectHandle ControllerOf(World& world, ObjectHandle character) noexcept {
    auto controller =
        world.With<Pawn>(character, [](Pawn& value) noexcept { return value.ControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle{};
}

Quatd RotationOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Quatd::Identity();
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    return rotation ? rotation.Value() : Quatd::Identity();
}

Vec3d BodyVelocityOf(World& world, ObjectHandle component) noexcept {
    auto velocity =
        world.With<PrimitiveComponent>(component, [](PrimitiveComponent& value) noexcept {
            return value.GetPhysicsLinearVelocity();
        });
    return velocity ? velocity.Value() : Vec3d();
}

} // namespace

// 35.5절 제동 substep 손계산: 입력 없는 걷기 한 프레임(1/60)은 substep 문턱(설정 최솟값 0.0166)을
// 넘어 반씩 두 번 나눠 v += (−마찰 × 배율 × v − 감속 × 방향) × dt를 한다(UE ApplyVelocityBraking).
TEST(CharacterMovement_BrakingSubsteps) {
    constexpr double StartSpeed = 600.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    fixture.Frames(2);
    REQUIRE(ModeOf(world, movement) == MovementMode::Walking);
    CharacterMovementSettings settings;
    CHECK(WithMovement(world, movement, [&settings](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings changed = value.Settings();
        // 설정 최솟값(0.0166 — UE ClampMin)이면 한 프레임(1/60)이 두 substep으로 나뉜다.
        changed.brakingSubStepTime = CharacterMovementComponent::MinBrakingSubStepSetting;
        CHECK(value.SetSettings(changed));
        settings = value.Settings();
        CHECK(value.SetVelocity(Vec3d(StartSpeed, 0.0, 0.0)));
    }));
    fixture.Frames(1);

    const double friction = settings.groundFriction * settings.brakingFrictionFactor;
    const double maxStep = CharacterMovementComponent::MinBrakingSubStepSetting;
    double speed = StartSpeed;
    double remaining = FrameSeconds;
    int substeps = 0;
    while (remaining >= CharacterMovementComponent::MinTickTime) {
        const double dt = remaining > maxStep ? math::Min(maxStep, remaining * 0.5) : remaining;
        remaining -= dt;
        speed += (-friction * speed - settings.brakingDecelerationWalking) * dt;
        ++substeps;
    }

    CHECK(substeps == 2);
    CHECK(Near(VelocityOf(world, movement).x, speed, 1.0e-6));
    CHECK(Near(VelocityOf(world, movement).y, 0.0, 1.0e-9));
}

// 35.5절: useControllerDesiredRotation이면 Controller 방향으로 rotationRate(기본 360°/s)씩 돈다(UE
// ComputeOrientToMovementRotation 대신 Controller 회전 — PhysicsRotation).
TEST(CharacterMovement_ControllerDesiredRotation) {
    constexpr double TargetYaw = 90.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter<Controller>(Vec3d(0.0, 0.0, StandHeight), character, movement));
    CHECK(world.With<Pawn>(character, [](Pawn& value) noexcept {
        value.SetUseControllerRotation(false, false, false);
    }));
    double yawRate = 0.0;
    CHECK(WithMovement(world, movement, [&yawRate](CharacterMovementComponent& value) noexcept {
        CharacterMovementSettings settings = value.Settings();
        settings.useControllerDesiredRotation = true;
        CHECK(value.SetSettings(settings));
        yawRate = settings.rotationRate.yaw;
    }));
    fixture.Frames(1);
    const ObjectHandle controller = ControllerOf(world, character);
    REQUIRE(!controller.IsNull());
    CHECK(world.With<Controller>(controller, [](Controller& value) noexcept {
        value.SetControlRotation(Rotator<double>(0.0, TargetYaw, 0.0));
    }));
    fixture.Frames(1);
    CHECK(Near(YawOf(world, character), yawRate * FrameSeconds, 1.0e-6));
    constexpr int TurnFrames = 20;
    fixture.Frames(TurnFrames);
    CHECK(Near(YawOf(world, character), TargetYaw, 1.0e-6));
}

// 35.5절 옆 중력(ERD89): 중력이 +X인 벽 위에서 orientRotationToMovement로 +Y로 걸으면 위(−X)를
// 유지한 채 앞이 +Y가 된다(중력 공간 yaw).
TEST(CharacterMovement_SidewaysGravityOrientsToMovement) {
    constexpr double WallFaceX = 300.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(
        !fixture.Block(Vec3d(WallFaceX + 100.0, 0.0, 0.0), Vec3d(100.0, 2000.0, 2000.0)).IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(WallFaceX - StandHeight, 0.0, 0.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetGravityDirection(Vec3d(1.0, 0.0, 0.0)));
        value.SetOrientRotationToMovement(true);
        value.SetMovementMode(MovementMode::Falling);
    }));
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
    constexpr int LandFrames = 10;
    fixture.Frames(LandFrames);
    REQUIRE(ModeOf(world, movement) == MovementMode::Walking);
    const Vec3d sideways(0.0, 1.0, 0.0);
    constexpr int WalkFrames = 40;
    for (int frame = 0; frame < WalkFrames; ++frame) {
        Push(world, character, sideways);
        fixture.Frames(1);
    }

    const Quatd rotation = RotationOf(world, character);
    constexpr double AxisTolerance = 1.0e-6;
    CHECK(NearVector(rotation.RotateVector(Vec3d(0.0, 0.0, 1.0)), Vec3d(-1.0, 0.0, 0.0),
                     AxisTolerance));
    CHECK(NearVector(rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)), sideways, AxisTolerance));
    CHECK(LocationOf(world, character).y > 0.0);
}

// 35.7절 끼임 탈출: 벽에 박힌 채 생긴 capsule은 첫 이동에서 침투를 풀고 벽 면에 붙어 선다(UE
// ResolvePenetration). 벽과 나란히(+Y) 밀어 밖으로 나가는 데 입력이 보태지지 않는다.
TEST(CharacterMovement_ResolvesSpawnPenetration) {
    constexpr double WallFaceX = 0.0;
    constexpr double Embedded = 24.0;
    // 벽 면에서 capsule 중심까지의 허용(cm) — 침투 해소의 되물림 여유.
    constexpr double ResolveSlack = 0.5;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    REQUIRE(
        !fixture.Block(Vec3d(WallFaceX - 100.0, 0.0, 200.0), Vec3d(100.0, 500.0, 200.0)).IsNull());
    const double radius = Character::DefaultCapsuleRadius;
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(WallFaceX + radius - Embedded, 0.0, StandHeight),
                                   character, movement));
    Push(world, character, Vec3d(0.0, 1.0, 0.0));
    fixture.Frames(1);
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    const Vec3d at = LocationOf(world, character);
    CHECK(at.x >= WallFaceX + radius - 0.1);
    CHECK(Near(at.x, WallFaceX + radius, ResolveSlack));
    CHECK(at.y > 0.0);
}

// 35.4절: 이동 중(StartNewPhysics 안 — 착지 이벤트)에 갱신 대상을 바꾸면 이동이 끝난 뒤에 바뀐다(UE
// bDeferUpdateMoveComponent).
TEST(CharacterMovement_DeferredUpdatedComponentSwap) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight + 50.0), character, movement));
    // 갱신 대상은 Character의 capsule만 받는다(UE SetUpdatedComponent).
    auto spare = world.AddComponent<CapsuleComponent>(character);
    REQUIRE(spare);
    const ObjectHandle capsule = CapsuleOf(world, character);
    struct SwapRecord {
        World* world = nullptr;
        ObjectHandle movement;
        ObjectHandle spare;
        int32 calls = 0;
        ObjectHandle duringEvent;
    } record{&world, movement, spare.Value(), 0, {}};
    CHECK(world.With<Character>(character, [&record](Character& value) noexcept {
        CHECK(value.landed.TryAddLambda([&record](const HitResult&) noexcept {
            ++record.calls;
            (void)WithMovement(*record.world, record.movement,
                               [&record](CharacterMovementComponent& movement) noexcept {
                                   CHECK(movement.SetUpdatedComponent(record.spare));
                                   record.duringEvent = movement.UpdatedComponent();
                               });
        }));
    }));
    constexpr int FallFrames = 60;
    for (int frame = 0; frame < FallFrames && record.calls == 0; ++frame) {
        fixture.Frames(1);
    }

    REQUIRE(record.calls == 1);
    CHECK(record.duringEvent == capsule);
    ObjectHandle updated;
    CHECK(WithMovement(world, movement, [&updated](CharacterMovementComponent& value) noexcept {
        updated = value.UpdatedComponent();
    }));
    CHECK(updated == spare.Value());
}

// 35.12절: 시뮬레이션하는 바닥(중력 꺼진 상자)에 서면 무게(질량 × 중력 ×
// standingDownwardForceScale)가 실려 아래로 움직인다. 배율 0이면 그대로, 배율 2면 1의 두 배
// 속도다(같은 시간 같은 질량 — UE ApplyDownwardForce).
TEST(CharacterMovement_DownwardForceOnSimulatingFloor) {
    constexpr double Scales[] = {0.0, 1.0, 2.0};
    double sinkSpeeds[3] = {};
    for (int index = 0; index < 3; ++index) {
        const double scale = Scales[index];
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        const ObjectHandle raft = fixture.Box<BlockActor>(
            Vec3d(0.0, 0.0, -50.0), Vec3d(300.0, 300.0, 50.0), ComponentMobility::Movable, true);
        REQUIRE(!raft.IsNull());
        CHECK(world.With<PrimitiveComponent>(
            raft, [](PrimitiveComponent& value) noexcept { value.SetEnableGravity(false); }));
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        CHECK(WithMovement(world, movement, [scale](CharacterMovementComponent& value) noexcept {
            CharacterMovementSettings settings = value.Settings();
            settings.standingDownwardForceScale = scale;
            CHECK(value.SetSettings(settings));
        }));
        constexpr int StandFrames = 30;
        fixture.Frames(StandFrames);
        sinkSpeeds[index] = -BodyVelocityOf(world, raft).z;
    }

    CHECK(math::Abs(sinkSpeeds[0]) < 1.0e-3);
    CHECK(sinkSpeeds[1] > 1.0);
    // 힘이 배율에 비례한다(감쇠·접촉 차이 여유 5%).
    constexpr double ProportionalTolerance = 0.05;
    CHECK(Near(sinkSpeeds[2] / sinkSpeeds[1], 2.0, 2.0 * ProportionalTolerance));
}

// 35.12절: 걸어 들어가 겹친 시뮬레이션 body(겹침 응답, 중력 꺼짐)는 닿음 충격량(CapsuleTouched)으로
// 밀려난다. capsule 안쪽 한쪽에 겹쳐 있는 body는 서 있는 capsule이 바깥으로 민다
// (ApplyRepulsionForce — 지나쳐 걸으면 양쪽 힘이 상쇄된다). 다른 하나는 0으로 둔다.
// enablePhysicsInteraction이 거짓이면 그대로다.
TEST(CharacterMovement_TouchAndRepulsionPushOverlappingBody) {
    constexpr double BodyX = 150.0;
    // capsule(반지름 34) 안쪽, 중심에서 +x로 20 cm.
    constexpr double InsideX = 20.0;
    enum class Case {
        NoInteraction,
        TouchOnly,
        RepulsionOnly
    };
    for (const Case which : {Case::NoInteraction, Case::TouchOnly, Case::RepulsionOnly}) {
        const bool interact = which != Case::NoInteraction;
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        const bool walks = which != Case::RepulsionOnly;
        const ObjectHandle body =
            walks ? fixture.Box<BlockActor>(Vec3d(BodyX, 0.0, 100.0), Vec3d(30.0, 30.0, 30.0),
                                            ComponentMobility::Movable, true)
                  : fixture.Box<BlockActor>(Vec3d(InsideX, 0.0, 100.0), Vec3d(10.0, 10.0, 10.0),
                                            ComponentMobility::Movable, true);
        REQUIRE(!body.IsNull());
        CHECK(world.With<PrimitiveComponent>(body, [](PrimitiveComponent& value) noexcept {
            value.SetEnableGravity(false);
            value.SetGenerateOverlapEvents(true);
            CHECK(value.SetCollisionResponseToAllChannels(CollisionResponse::Overlap));
        }));
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        CHECK(WithMovement(world, movement,
                           [interact, which](CharacterMovementComponent& value) noexcept {
                               CharacterMovementSettings settings = value.Settings();
                               settings.enablePhysicsInteraction = interact;
                               if (which == Case::TouchOnly) {
                                   settings.repulsionForce = 0.0;
                               } else if (which == Case::RepulsionOnly) {
                                   settings.touchForceFactor = 0.0;
                               }

                               CHECK(value.SetSettings(settings));
                           }));
        const Vec3d forward(1.0, 0.0, 0.0);
        constexpr int WalkFrames = 40;
        for (int frame = 0; frame < WalkFrames; ++frame) {
            if (walks) {
                Push(world, character, forward);
            }

            fixture.Frames(1);
        }

        const Vec3d pushed = BodyVelocityOf(world, body);
        if (interact) {
            // 바깥(+x)으로 민다. 밀어내기는 작은 일정 힘이라 속도가 작다.
            constexpr double MinTouchPush = 1.0;
            constexpr double MinRepulsionPush = 0.01;
            CHECK(pushed.x > (which == Case::TouchOnly ? MinTouchPush : MinRepulsionPush));
            CHECK(math::Abs(pushed.y) < 1.0e-3);
        } else {
            CHECK(NearVector(pushed, Vec3d(), 1.0e-3));
        }
    }
}

// --- CM13c 둘째 묶음(35.14절 끝): 헤엄 시험 빈틈 ---

// 35.14절: 물 벽 앞에서 위로 헤엄쳐 수면을 벗어날 때 Controller가 위를 보고 벽 위가 트였으면
// 물 밖으로 뛴다(CheckWaterJump → 중력 공간 Z 속도 = outOfWaterZ) — 수면 위 30 cm 턱에 올라선다.
// Controller pitch가 jumpOutOfWaterPitch와 같으면(UE는 엄격한 > — CMC:6810) 뛰지 못한다.
TEST(CharacterMovement_JumpsOutOfWaterOntoLedge) {
    constexpr double WaterTop = 0.0;
    constexpr double LedgeTop = 30.0;
    constexpr double WallFaceX = 100.0;
    constexpr int SwimFrames = 300;
    for (const bool lookUp : {false, true}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor(-600.0).IsNull());
        REQUIRE(!fixture
                     .Block(Vec3d(WallFaceX + 200.0, 0.0, (LedgeTop - 600.0) * 0.5),
                            Vec3d(200.0, 1000.0, (LedgeTop + 600.0) * 0.5))
                     .IsNull());
        VolumeDesc pool;
        pool.center = Vec3d(0.0, 0.0, WaterTop - 300.0);
        pool.halfExtent = Vec3d(1000.0, 1000.0, 300.0);
        pool.water = true;
        pool.fluidFriction = PoolFluidFriction;
        REQUIRE(!SpawnVolume(world, pool).IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter<Controller>(Vec3d(0.0, 0.0, WaterTop - 200.0), character,
                                                   movement));
        REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 10));
        const ObjectHandle controller = ControllerOf(world, character);
        REQUIRE(!controller.IsNull());
        double pitchLimit = 0.0;
        CHECK(WithMovement(world, movement,
                           [&pitchLimit](CharacterMovementComponent& value) noexcept {
                               pitchLimit = value.Settings().jumpOutOfWaterPitch;
                           }));
        const double pitch = lookUp ? pitchLimit + 1.0 : pitchLimit;
        CHECK(world.With<Controller>(controller, [pitch](Controller& value) noexcept {
            value.SetControlRotation(Rotator<double>(pitch, 0.0, 0.0));
        }));
        const Vec3d upAndForward = Vec3d(1.0, 0.0, 1.0) * (1.0 / math::Sqrt(2.0));
        bool onLedge = false;
        for (int frame = 0; frame < SwimFrames && !onLedge; ++frame) {
            Push(world, character, upAndForward);
            fixture.Frames(1);
            onLedge = ModeOf(world, movement) == MovementMode::Walking &&
                      LocationOf(world, character).x > WallFaceX;
        }

        CHECK(onLedge == lookUp);
        if (lookUp) {
            CHECK(Near(LocationOf(world, character).z, LedgeTop + StandHeight, HeightTolerance));
        } else {
            CHECK(LocationOf(world, character).x < WallFaceX);
            CHECK(LocationOf(world, character).z < LedgeTop);
        }
    }
}

// 35.14절 옆 중력(ERD89): 중력이 +X면 capsule 위는 −X다. 물(x ≥ 수면)에 반쯤 든 capsule의
// 잠긴 비율은 위 끝(중심 − X × 반 높이)에서 아래 끝으로 그은 선분이 물에 들어가는 비율이다.
TEST(CharacterMovement_SidewaysGravityImmersionDepth) {
    constexpr double SurfaceX = 0.0;
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    VolumeDesc pool;
    pool.center = Vec3d(SurfaceX + 1000.0, 0.0, 0.0);
    pool.halfExtent = Vec3d(1000.0, 1000.0, 1000.0);
    pool.water = true;
    REQUIRE(!SpawnVolume(world, pool).IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(SurfaceX + 30.0, 0.0, 0.0), character, movement));
    CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(value.SetGravityDirection(Vec3d(1.0, 0.0, 0.0)));
    }));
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
    REQUIRE(FramesUntilMode(fixture, movement, MovementMode::Swimming, 10));
    const double halfHeight = Character::DefaultCapsuleHalfHeight;
    const double top = LocationOf(world, character).x - halfHeight;
    const double expected = 1.0 - (SurfaceX - top) / (2.0 * halfHeight);
    double depth = 0.0;
    CHECK(WithMovement(world, movement, [&depth](CharacterMovementComponent& value) noexcept {
        depth = value.ImmersionDepth();
    }));
    CHECK(expected > 0.0);
    CHECK(expected < 1.0);
    CHECK(Near(depth, expected, 1.0e-6));
}

// 36.5절: AddRadialImpulse·AddRadialForce는 반경 밖이면 무시하고, 바깥 방향으로 Linear 감쇠 크기를
// AddImpulse·AddForce로 넘긴다. 원점이 갱신 대상 위치와 같으면 방향이 0이다.
TEST(CharacterMovement_RadialImpulseAndForce) {
    constexpr double Radius = 200.0;
    constexpr double Distance = 100.0;
    constexpr double Speed = 300.0;  // cm/s(속도 변화)
    constexpr double Force = 6000.0; // kg·cm/s²(질량 100 kg → 60 cm/s²)
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    const Vec3d at(0.0, 0.0, 5000.0);
    REQUIRE(fixture.SpawnCharacter(at, character, movement));
    // Custom 모드는 PhysCustom이 비어 속도가 그대로라 쌓인 힘만 보인다.
    CHECK(WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        value.SetMovementMode(MovementMode::Custom);
        CHECK(value.SetVelocity(Vec3d()));
        const Vec3d location = at;
        value.AddRadialImpulse(location - Vec3d(Distance, 0.0, 0.0), Radius, Speed,
                               RadialFalloff::Linear, true);
        value.AddRadialImpulse(location - Vec3d(0.0, 3.0 * Radius, 0.0), Radius, Speed,
                               RadialFalloff::Constant, true);
        value.AddRadialImpulse(location, Radius, Speed, RadialFalloff::Constant, true);
        value.AddRadialForce(location - Vec3d(0.0, 0.0, Distance), Radius, Force,
                             RadialFalloff::Constant);
        // velocityChange 거짓이면 질량으로 나눈다(−Y 방향).
        value.AddRadialImpulse(location + Vec3d(0.0, Distance, 0.0), Radius, Speed,
                               RadialFalloff::Constant, false);
    }));
    fixture.Frames(1);
    const double mass = CharacterMovementSettings{}.mass;
    CHECK(NearVector(
        VelocityOf(world, movement),
        Vec3d(Speed * (1.0 - Distance / Radius), -Speed / mass, Force / mass * FrameSeconds),
        1.0e-6));
}

// 36.4절: RadialForceComponent의 FireImpulse는 Character capsule을 갱신 대상으로 둔 이동 컴포넌트를
// 민다. capsule이 ignoreRadialImpulse면 밀지 않는다.
TEST(CharacterMovement_RadialForceComponentPushesCharacter) {
    constexpr double Speed = 300.0; // cm/s(속도 변화)
    constexpr double Distance = 100.0;
    for (const bool ignore : {false, true}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        ObjectHandle character;
        ObjectHandle movement;
        const Vec3d at(0.0, 0.0, 500.0);
        REQUIRE(fixture.SpawnCharacter(at, character, movement));
        auto capsule = world.With<Character>(
            character, [](Character& value) noexcept { return value.CapsuleComponentHandle(); });
        REQUIRE(capsule);
        // 시험 World에는 Pawn profile 표가 없을 수 있어 object type을 직접 둔다.
        CHECK(world.With<PrimitiveComponent>(
            capsule.Value(), [&](PrimitiveComponent& value) noexcept {
                CHECK(value.SetCollisionObjectType(CollisionChannel::Pawn));
                value.SetIgnoreRadialImpulse(ignore);
            }));
        CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
            value.SetMovementMode(MovementMode::Custom);
            CHECK(value.SetVelocity(Vec3d()));
        }));
        auto actor = world.SpawnActorDeferred<BlockActor>();
        REQUIRE(actor);
        auto radial = world.AddComponent<RadialForceComponent>(actor.Value());
        REQUIRE(radial);
        CHECK(world.With<RadialForceComponent>(
            radial.Value(), [&](RadialForceComponent& value) noexcept {
                (void)value.SetRelativeLocation(at - Vec3d(Distance, 0.0, 0.0));
                value.SetFalloff(RadialFalloff::Linear);
                (void)value.SetImpulseStrength(static_cast<float>(Speed));
                value.SetImpulseVelocityChange(true);
                (void)value.SetEnabled(false);
            }));
        REQUIRE(world.FinishSpawning(actor.Value()));
        CHECK(world.With<RadialForceComponent>(
            radial.Value(), [](RadialForceComponent& value) noexcept { value.FireImpulse(); }));
        fixture.Frames(1);
        CHECK(NearVector(
            VelocityOf(world, movement),
            Vec3d(ignore ? 0.0 : Speed * (1.0 - Distance / RadialForceComponent::DefaultRadius),
                  0.0, 0.0),
            1.0e-6));
    }
}

// 36.4절·36.8절 3항: 켜진 RadialForceComponent는 Tick마다 지속 힘을 Character 이동 컴포넌트에도
// 넘긴다(Constant 크기 / 질량 × dt). capsule이 ignoreRadialForce면 넘기지 않는다(UE는 넘긴다).
TEST(CharacterMovement_RadialForceComponentSteadyForce) {
    constexpr double Force = 6000.0; // kg·cm/s²(질량 100 kg → 60 cm/s²)
    constexpr double Distance = 100.0;
    for (const bool ignore : {false, true}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        ObjectHandle character;
        ObjectHandle movement;
        const Vec3d at(0.0, 0.0, 500.0);
        REQUIRE(fixture.SpawnCharacter(at, character, movement));
        auto capsule = world.With<Character>(
            character, [](Character& value) noexcept { return value.CapsuleComponentHandle(); });
        REQUIRE(capsule);
        CHECK(world.With<PrimitiveComponent>(
            capsule.Value(), [&](PrimitiveComponent& value) noexcept {
                CHECK(value.SetCollisionObjectType(CollisionChannel::Pawn));
                value.SetIgnoreRadialForce(ignore);
            }));
        CHECK(WithMovement(world, movement, [](CharacterMovementComponent& value) noexcept {
            value.SetMovementMode(MovementMode::Custom);
            CHECK(value.SetVelocity(Vec3d()));
        }));
        auto actor = world.SpawnActorDeferred<BlockActor>();
        REQUIRE(actor);
        auto radial = world.AddComponent<RadialForceComponent>(actor.Value());
        REQUIRE(radial);
        CHECK(world.With<RadialForceComponent>(
            radial.Value(), [&](RadialForceComponent& value) noexcept {
                (void)value.SetRelativeLocation(at - Vec3d(Distance, 0.0, 0.0));
                CHECK(value.SetForceStrength(static_cast<float>(Force)));
            }));
        REQUIRE(world.FinishSpawning(actor.Value()));
        // 방사 컴포넌트와 이동 컴포넌트의 Tick 순서는 정하지 않았으므로 첫 프레임 힘이 그 프레임
        // 이동에 들어갈지 다음 프레임일지 모른다. 이미 힘이 도는 두 프레임 사이의 증가분을 잰다.
        fixture.Frames(2);
        const Vec3d before = VelocityOf(world, movement);
        fixture.Frames(1);
        const double expected = Force / CharacterMovementSettings{}.mass * FrameSeconds;
        CHECK(NearVector(VelocityOf(world, movement) - before,
                         Vec3d(ignore ? 0.0 : expected, 0.0, 0.0), 1.0e-6));
        CHECK(ignore ? before.Length() == 0.0 : before.x > 0.0);
    }
}

// Docs/Design/Navigation 4.6절 NV2a: Pawn canAffectNavigationGeneration 기본 거짓이 capsule을
// navmesh 관여에서 뺀다(UE ACharacter::UpdateNavigationRelevance). 켜면 capsule이 관여할 수 있다.
TEST(CharacterMovement_CapsuleSkipsNavigation) {
    Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto spawned = world.SpawnActor<Character>();
    REQUIRE(spawned);
    const ObjectHandle character = spawned.Value();
    auto capsuleHandle = world.With<Character>(
        character, [](Character& value) noexcept { return value.CapsuleComponentHandle(); });
    REQUIRE(capsuleHandle);
    auto affects = [&]() noexcept {
        auto value = world.With<CapsuleComponent>(
            capsuleHandle.Value(),
            [](CapsuleComponent& capsule) noexcept { return capsule.CanEverAffectNavigation(); });
        return value && value.Value();
    };
    CHECK(world
              .With<Character>(
                  character,
                  [](Character& value) noexcept { return !value.CanAffectNavigationGeneration(); })
              .Value());
    CHECK(!affects());
    REQUIRE(world.With<Character>(character, [](Character& value) noexcept {
        value.SetCanAffectNavigationGeneration(true);
    }));
    CHECK(affects());
    REQUIRE(world.With<Character>(character, [](Character& value) noexcept {
        value.SetCanAffectNavigationGeneration(false);
    }));
    CHECK(!affects());
}

} // namespace gameplay_character_movement_tests_file
