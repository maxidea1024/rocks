#pragma once

// 캐릭터 이동 시험의 공용 고정 장치다(CharacterMovementTests·CharacterMovementScopedTests —
// Docs/Design/EngineRuntime 35장, PhysicsModule 11.3절).
#include <World/Navigation/AvoidanceManager.h>
#include <Base/InitializerList.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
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
#include <Navigation/NavigationWorldSubsystem.h>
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

namespace character_movement_test_support {

using namespace rocks;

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
// navigation World의 충돌 profile 층이다. 엔진 기본(Engine.json5)과 같은 'NoCollision'만 두어
// 경계 volume이 막지 않게 한다. 나머지 profile은 표에 없어 각자 custom 값(막음)을 쓴다
// (CollisionData 5절 — 바닥 상자·capsule이 그 값으로 막는다).
constexpr const char* NoCollisionProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "NoCollision", "collisionEnabled": "NoCollision", "objectTypeName": "WorldStatic",
      "customResponses": [ { "channel": "Visibility", "response": "Ignore" },
                           { "channel": "Camera", "response": "Ignore" } ] }
  ] } })";

inline bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

inline bool NearVector(const Vec3d& value, const Vec3d& expected,
                       double tolerance = Tolerance) noexcept {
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

inline Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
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
    // withAvoidance면 RVO 회피 관리자도 넣는다(Docs/Design/AiRuntime 10.9절). withNavigation이면
    // navmesh·crowd를 두는 NavigationWorldSubsystem과 'NoCollision' profile 설정 층도 넣는다(crowd
    // Character 시험 — ER 42.21절).
    explicit Fixture(bool withPhysics, bool withAvoidance = false,
                     bool withNavigation = false) noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        usize count = 0;
        if (withPhysics) {
            subsystems[count++] = PhysicsWorldSubsystem::Type();
        }

        if (withAvoidance) {
            subsystems[count++] = AvoidanceManager::Type();
        }

        if (withNavigation) {
            subsystems[count++] = NavigationWorldSubsystem::Type();
            profileLayer = StringView(NoCollisionProfileLayer);
        }

        if (count != 0) {
            game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, count);
        }

        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterTestTypes;
    }

    Result<void> Start() noexcept {
        if (!profileLayer.IsEmpty()) {
            if (auto installed = InstallProfileLayer(); !installed) {
                return installed;
            }
        }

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
    // control rotation을 직접 두는 시험은 기반 Controller를 쓴다. 겹친 채 시작하려면 method를
    // AlwaysSpawn으로 준다.
    template <class ControllerType = AiController>
    bool SpawnCharacter(const Vec3d& at, ObjectHandle& character, ObjectHandle& movement,
                        SpawnCollisionMethod method = SpawnCollisionMethod::Default) noexcept {
        World& world = Current();
        SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One()));
        params.spawnCollision = method;
        auto spawned = world.SpawnActor<Character>(params);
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

    // 충돌 profile 층을 얹은 설정 문맥을 Engine에 넘긴다.
    Result<void> InstallProfileLayer() noexcept {
        auto made = UniquePtr<test::config::ConfigFixture>::TryMake(allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        settings = Move(made.Value());
        rocks::config::ConfigContext& context = settings->Context();
        if (auto registered = RegisterCollisionTypes(settings->registration); !registered) {
            return registered;
        }

        if (auto registered = context.RegisterSettings<CollisionSettings>(); !registered) {
            return Result<void>::Failure(registered.Error());
        }

        if (auto added = context.AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5",
                                              "Engine", "<engine>", profileLayer);
            !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto synced = context.Sync(); !synced) {
            return Result<void>::Failure(synced.Error());
        }

        // 호스트처럼 설정 문맥과 엔진이 이름 pool 하나를 나눈다(navigation area 이름 다시 intern
        // Warning이 없다).
        config.settings = &context;
        config.sharedNames = &settings->names;
        return Result<void>::Success();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[3];
    StringView profileLayer;
    UniquePtr<test::config::ConfigFixture> settings;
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

inline Vec3d VelocityOf(World& world, ObjectHandle movement) noexcept {
    Vec3d velocity;
    (void)WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        velocity = value.Velocity();
    });
    return velocity;
}

inline MovementMode ModeOf(World& world, ObjectHandle movement) noexcept {
    MovementMode mode = MovementMode::None;
    (void)WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        mode = value.GetMovementMode();
    });
    return mode;
}

inline Vec3d LocationOf(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Vec3d();
    }

    auto location = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    return location ? location.Value() : Vec3d();
}

inline double YawOf(World& world, ObjectHandle character) noexcept {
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

inline void Push(World& world, ObjectHandle character, const Vec3d& direction) noexcept {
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

inline bool Watch(World& world, ObjectHandle character, ModeRecord* record) noexcept {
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

} // namespace character_movement_test_support
