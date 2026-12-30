// Pawn·이동의 KillZ·월드 경계 시험이다(Docs/Design/WorldSettings 3.4.4절 WT5c): Pawn 경계 밖 처리
// (Controller 종류별 파괴·떼기, 재진입 막기), PlayerController FellOutOfWorld 무시,
// Floating·Spectator LimitWorldBounds, Character 이동 Tick 시작 판정.
#include "CharacterMovementTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/SpectatorPawnMovement.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsValues.h>

using namespace rocks;
namespace gameplay_pawn_kill_z_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
// 경계 밖 거리(cm — HalfWorldMax보다 1 km 멀다)다.
constexpr double OutsideDistance = HalfWorldMax + 100000.0;
// LimitWorldBounds: Pawn보다 100 cm 위의 KillZ면 속도 Z는 100 + 2다(UE FloatingPawnMovement:93).
constexpr double KillZAbove = 100.0;
constexpr double LimitMargin = 2.0;
constexpr double ShortLifeSpan = 0.1;
constexpr double LongLifeSpan = 1.0;
constexpr double KeptLifeSpan = 5.0;
// LifeSpan 0.1초가 지나고 남는 프레임이다. 1초 LifeSpan은 0.5초 뒤에 남고 1.1초 뒤에 없다(5초
// 타이머가 1초로 다시 걸렸는지 본다).
constexpr int ShortLifeFrames = 10;
constexpr int HalfSecondFrames = 30;
constexpr int PastOneSecondFrames = 36;
// Character 낙하: KillZ −100을 지나는 데 약 27 프레임(0.45초)이다.
constexpr double CharacterKillZ = -100.0;
constexpr int CharacterFallFrames = 60;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// root SceneComponent와 Floating(또는 Spectator) 이동을 가진 Pawn이다. TurnOff 수를 세고,
// reenter면 TurnOff 안에서 OutsideWorldBounds를 다시 부른다(재진입 막기 확인).
class BoundsPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(BoundsPawn, Pawn, 0x2b7e91c4d06a3f85ull, 0xc4019d6e7f2a58b3ull)

public:
    explicit BoundsPawn(Allocator& allocator) noexcept : Pawn(allocator) {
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

    void TurnOff() noexcept override {
        ++turnOffs;
        if (reenter) {
            OutsideWorldBounds();
        }

        Pawn::TurnOff();
    }

    static void Reset() noexcept {
        spectator = false;
        reenter = false;
        turnOffs = 0;
    }

    static inline bool spectator = false;
    static inline bool reenter = false;
    static inline int turnOffs = 0;
};

class BoundsDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(BoundsDirector, GameDirector, 0x83d5f02a1c9e47b6ull, 0x1fa6c38e5b0d92e7ull)

public:
    explicit BoundsDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        defaultPawnType = ObjectTypeIdOf<BoundsPawn>();
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<BoundsPawn>(types);
    if (registered) {
        registered = RegisterOne<BoundsDirector>(types);
    }

    return registered;
}

// 플레이어가 BoundsPawn을 조종하는 게임이다(물리 장면 없음 — 대상은 sweep 없이 움직인다).
struct Fixture {
    Fixture() noexcept {
        BoundsPawn::Reset();
        game.defaultDirectorType = ObjectTypeIdOf<BoundsDirector>();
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
        BoundsPawn::Reset();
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

    // 플레이어 Controller가 조종하는 Pawn이다.
    ObjectHandle PlayerPawn() noexcept {
        auto pawn = Current().With<Controller>(
            PlayerController(), [](Controller& value) noexcept { return value.PawnHandle(); });
        return pawn ? pawn.Value() : ObjectHandle{};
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

bool SetKillZ(World& world, double killZ, bool checks = true) noexcept {
    auto written = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        settings.killZ = killZ;
        settings.enableWorldBoundsChecks = checks;
    });
    world.RefreshWorldSettingsValues();
    return written.IsOk();
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

bool MoveRoot(World& world, ObjectHandle actor, const Vec3d& location) noexcept {
    return world
        .With<SceneComponent>(
            RootOf(world, actor),
            [&](SceneComponent& scene) noexcept { return scene.SetRelativeLocation(location); })
        .IsOk();
}

double RootZ(World& world, ObjectHandle actor) noexcept {
    auto z = world.With<SceneComponent>(RootOf(world, actor), [](SceneComponent& scene) noexcept {
        return scene.WorldLocation().z;
    });
    return z ? z.Value() : 0.0;
}

bool StillInWorld(World& world, ObjectHandle actor) noexcept {
    auto checked =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.CheckStillInWorld(); });
    return checked && checked.Value();
}

bool Gone(World& world, ObjectHandle actor) noexcept {
    return !world.With<Actor>(actor, [](Actor&) noexcept {}).IsOk() ||
           world.IsPendingDestroy(actor);
}

ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept {
    auto controller =
        world.With<Pawn>(pawn, [](Pawn& value) noexcept { return value.ControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle{};
}

double VelocityZ(World& world, ObjectHandle pawn) noexcept {
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (!movement) {
        return 0.0;
    }

    auto velocity = world.With<MovementComponent>(
        movement.Value(), [](MovementComponent& value) noexcept { return value.Velocity().z; });
    return velocity ? velocity.Value() : 0.0;
}

} // namespace

// 3.4.4절 Pawn: Controller가 없거나 AI면 경계 밖 판정에서 파괴한다.
TEST(KillZPawn_OutsideBoundsDestroysUnlessPlayer) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto lone = world.SpawnActor<BoundsPawn>();
    auto pawn = world.SpawnActor<BoundsPawn>();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(lone && pawn && ai);
    REQUIRE(world.With<Controller>(
        ai.Value(), [&](Controller& value) noexcept { return value.Possess(pawn.Value()); }));
    for (const ObjectHandle actor : {lone.Value(), pawn.Value()}) {
        REQUIRE(MoveRoot(world, actor, Vec3d(OutsideDistance, 0.0, 0.0)));
        CHECK(!StillInWorld(world, actor));
        CHECK(world.IsPendingDestroy(actor));
    }

    CHECK(BoundsPawn::turnOffs == 0);
}

// 3.4.4절 Pawn: PlayerController가 조종하면 파괴하지 않고 떼고(조종 해제) TurnOff → 게임 숨김 →
// LifeSpan Clamp(initialLifeSpan, 0.1, 1)이다. LifeSpan이 지나면 사라진다.
TEST(KillZPawn_PlayerPawnDetachesAndExpires) {
    for (const double initial : {0.0, KeptLifeSpan}) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        const ObjectHandle controller = fixture.PlayerController();
        const ObjectHandle pawn = fixture.PlayerPawn();
        REQUIRE(!controller.IsNull() && !pawn.IsNull());
        if (initial > 0.0) {
            REQUIRE(world.With<Actor>(
                pawn, [initial](Actor& value) noexcept { return value.SetLifeSpan(initial); }));
        }

        REQUIRE(MoveRoot(world, pawn, Vec3d(0.0, -OutsideDistance, 0.0)));
        CHECK(!StillInWorld(world, pawn));
        CHECK(!world.IsPendingDestroy(pawn));
        CHECK(BoundsPawn::turnOffs == 1);
        CHECK(ControllerOf(world, pawn).IsNull());
        auto controlled = world.With<Controller>(
            controller, [](Controller& value) noexcept { return value.PawnHandle(); });
        CHECK(controlled && controlled.Value().IsNull());
        auto state = world.With<Actor>(pawn, [](Actor& value) noexcept {
            return value.IsHidden() && !value.GetActorEnableCollision();
        });
        CHECK(state && state.Value());
        auto life =
            world.With<Actor>(pawn, [](Actor& value) noexcept { return value.InitialLifeSpan(); });
        REQUIRE(life);
        CHECK(Near(life.Value(), initial > 0.0 ? LongLifeSpan : ShortLifeSpan));
        if (initial == 0.0) {
            fixture.Frames(ShortLifeFrames);
            CHECK(Gone(world, pawn));
        } else {
            fixture.Frames(HalfSecondFrames);
            CHECK(!Gone(world, pawn));
            fixture.Frames(PastOneSecondFrames);
            CHECK(Gone(world, pawn));
        }
    }
}

// 3.4.4절 Pawn: 처리 중 다시 들어오면(TurnOff 안에서 다시 부름) 아무것도 하지 않는다. 처리가
// 끝나면 표지가 풀려 다시 받는다(이제 Controller가 없어 파괴한다).
TEST(KillZPawn_OutsideBoundsIgnoresReentry) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle pawn = fixture.PlayerPawn();
    REQUIRE(!pawn.IsNull());
    BoundsPawn::reenter = true;
    REQUIRE(world.With<Pawn>(pawn, [](Pawn& value) noexcept { value.OutsideWorldBounds(); }));
    CHECK(BoundsPawn::turnOffs == 1);
    CHECK(!world.IsPendingDestroy(pawn));
    BoundsPawn::reenter = false;
    REQUIRE(world.With<Pawn>(pawn, [](Pawn& value) noexcept { value.OutsideWorldBounds(); }));
    CHECK(BoundsPawn::turnOffs == 1);
    CHECK(world.IsPendingDestroy(pawn));
}

// 3.4.4절: PlayerController는 KillZ 아래에서도 FellOutOfWorld가 아무것도 하지 않는다(UE
// APlayerController::FellOutOfWorld 빈 재정의).
TEST(KillZPawn_PlayerControllerIgnoresFellOut) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle controller = fixture.PlayerController();
    REQUIRE(!controller.IsNull());
    REQUIRE(world.With<Actor>(controller, [](Actor& value) noexcept { value.FellOutOfWorld(); }));
    CHECK(!world.IsPendingDestroy(controller));
    auto state = world.With<Actor>(controller, [](Actor& value) noexcept {
        return !value.IsHidden() && value.GetActorEnableCollision();
    });
    CHECK(state && state.Value());
    CHECK(!fixture.PlayerPawn().IsNull());
}

// 3.4.4절 LimitWorldBounds: Floating·Spectator 이동은 KillZ 아래면 입력 적용 뒤 속도 Z를
// Min(maxSpeed, killZ − z + 2)로 고친다(파괴하지 않는다). 경계 검사를 끄면 고치지 않는다.
TEST(KillZPawn_FloatingLimitsWorldBounds) {
    for (const bool spectator : {false, true}) {
        for (const bool checks : {true, false}) {
            Fixture fixture;
            BoundsPawn::spectator = spectator;
            REQUIRE(fixture.Start());
            World& world = fixture.Current();
            const ObjectHandle pawn = fixture.PlayerPawn();
            REQUIRE(!pawn.IsNull());
            const double z = RootZ(world, pawn);
            REQUIRE(SetKillZ(world, z + KillZAbove, checks));
            fixture.Frames(1);
            CHECK(Near(VelocityZ(world, pawn), checks ? KillZAbove + LimitMargin : 0.0));
            CHECK(!Gone(world, pawn));
        }
    }
}

// 3.4.4절 Character: 이동 Tick 시작 판정이 KillZ 아래 Character를 FellOutOfWorld로 없앤다(물리
// 장면 없음 — 물리 결과 판정이 아니라 이동 판정이다). KillZ 위에서 떨어지는 동안은 남는다.
TEST(KillZPawn_CharacterFallsOut) {
    character_movement_test_support::Fixture fixture(false);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(), character, movement));
    REQUIRE(SetKillZ(world, CharacterKillZ));
    fixture.Frames(1);
    CHECK(!Gone(world, character));
    fixture.Frames(CharacterFallFrames);
    CHECK(Gone(world, character));
}

} // namespace gameplay_pawn_kill_z_tests_file
