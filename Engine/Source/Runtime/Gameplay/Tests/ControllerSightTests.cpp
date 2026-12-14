#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/GenericTeamId.generated.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Gameplay/Ai/IAiPerceptionListener.generated.h>
#include <Gameplay/Ai/IAiPerceptionListener.h>
#include <Gameplay/Ai/IGenericTeamAgent.generated.h>
#include <Gameplay/Ai/IGenericTeamAgent.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Object/Interface.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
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

// team·눈 시점·시야 검사·Actor 관찰자·AiController perception 연결 시험이다(Docs/Design/AiRuntime
// 9.2–9.6절, AI5a). 시야 시험은 PhysicsWorldSubsystem을 넣은 World에서 Visibility를 막는 상자로
// 가린다. 시험마다 따로 떨어진 줄(y)에 관찰자·대상·벽을 두고 frame을 돌리지 않는다(Character가
// 떨어지지 않는다).
namespace rocks::gameplay_controller_sight_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
// 관찰자·대상의 높이(cm)다.
constexpr double LaneHeight = 200.0;
// 관찰자에서 대상까지 x 거리(cm)다.
constexpr double TargetDistance = 500.0;
// 벽 x 위치(cm)다(관찰자와 대상 사이).
constexpr double WallX = 250.0;
// 줄 사이 y 간격(cm)이다.
constexpr double LaneSpacing = 1000.0;
// 벽 반폭(cm)이다: 얇은 x, 줄 하나를 덮는 y.
constexpr double WallHalfThickness = 10.0;
constexpr double WallHalfWidth = 200.0;
// 모두 가리는 벽의 반 높이(cm)다.
constexpr double TallWallHalfHeight = 500.0;
// 낮은 벽의 윗면 z(cm)다: 눈(264)에서 대상 중심(200)으로 가는 선은 x 250에서 z 232라 막히고, 머리
// (288)로 가는 선은 z 276이라 지나간다.
constexpr double LowWallTop = 250.0;
constexpr double LowWallBottom = -500.0;
// 기둥 반폭(cm)이다: 중심선은 막고, 옆 점(±34)으로 가는 선은 x 250에서 |y| ≈ 16–18이라 지나간다.
constexpr double PillarHalfWidth = 10.0;
// FarSightThreshold(8000) 너머 대상 거리(cm)다.
constexpr double FarTargetDistance = 9000.0;
// 먼 대상 앞 낮은 벽 x(cm)다(중심선 z ≈ 202 막힘, 머리선 z ≈ 287 지나감).
constexpr double FarWallX = 8750.0;
constexpr uint8 RedTeam = 1;
constexpr uint8 BlueTeam = 2;

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= Tolerance;
}

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

// Visibility를 막는 상자 하나를 가진 Actor다(벽·기둥·Pawn 아닌 대상).
class SightBlockActor final : public Actor {
    ROCKS_NATIVE_TYPE(SightBlockActor, Actor, 0x5d2a9c47e18b3f60ull, 0xb93e14c7a05d82f1ull)

public:
    explicit SightBlockActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

Result<void> RegisterSightTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<SightBlockActor>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

// 마지막 시험 판정 함수다: 모두 Neutral.
TeamAttitude AllNeutralAttitude(GenericTeamId, GenericTeamId) noexcept {
    return TeamAttitude::Neutral;
}

// Actor 관찰자가 받은 알림 기록이다.
struct PlayRecord {
    static constexpr usize MaxEntries = 8;
    ObjectHandle actors[MaxEntries];
    ActorPlayChange changes[MaxEntries] = {};
    usize count = 0;

    usize CountOf(ObjectHandle actor, ActorPlayChange change) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            if (actors[index] == actor && changes[index] == change) {
                ++found;
            }
        }

        return found;
    }
};

void RecordPlay(void* context, ObjectHandle actor, ActorPlayChange change) noexcept {
    auto& record = *static_cast<PlayRecord*>(context);
    if (record.count < PlayRecord::MaxEntries) {
        record.actors[record.count] = actor;
        record.changes[record.count] = change;
        ++record.count;
    }
}

struct SightFixture {
    SightFixture() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "SightField";
        subsystems[0] = PhysicsWorldSubsystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterSightTestTypes;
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

    ~SightFixture() {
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

    // Visibility를 막는 정적 상자(중심 at, 반폭 halfExtent)를 가진 Actor다.
    ObjectHandle Block(const Vec3d& at, const Vec3d& halfExtent) noexcept {
        World& world = Current();
        auto actor = world.SpawnActorDeferred<SightBlockActor>();
        if (!actor) {
            return {};
        }

        auto box = world.AddComponent<BoxComponent>(actor.Value());
        if (!box) {
            return {};
        }

        (void)world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
            (void)value.SetBoxExtent(halfExtent);
            (void)value.SetRelativeLocation(at);
            (void)value.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                      CollisionResponse::Block);
        });
        auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(box.Value());
        });
        if (!rooted || !world.FinishSpawning(actor.Value())) {
            return {};
        }

        return actor.Value();
    }

    // 줄 y의 x 위치에 바닥부터 top까지 벽을 둔다.
    ObjectHandle Wall(double x, double y, double bottom, double top, double halfWidth) noexcept {
        const double halfHeight = (top - bottom) * 0.5;
        return Block(Vec3d(x, y, bottom + halfHeight),
                     Vec3d(WallHalfThickness, halfWidth, halfHeight));
    }

    ObjectHandle TallWall(double x, double y) noexcept {
        return Block(Vec3d(x, y, LaneHeight),
                     Vec3d(WallHalfThickness, WallHalfWidth, TallWallHalfHeight));
    }

    ObjectHandle Character(const Vec3d& at) noexcept {
        auto spawned = Current().SpawnActor<rocks::Character>(
            SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
        return spawned ? spawned.Value() : ObjectHandle();
    }

    // ControllerType이 at의 Character를 조종하게 한다(반환: Controller).
    template <class ControllerType>
    ObjectHandle Observer(const Vec3d& at) noexcept {
        World& world = Current();
        const ObjectHandle pawn = Character(at);
        auto controller = world.SpawnActor<ControllerType>();
        if (pawn.IsNull() || !controller) {
            return {};
        }

        auto possessed = world.With<Controller>(
            controller.Value(), [&](Controller& value) noexcept { return value.Possess(pawn); });
        return possessed ? controller.Value() : ObjectHandle();
    }

    bool Sees(ObjectHandle controller, ObjectHandle target, Optional<Vec3d> viewPoint = {},
              bool alternateChecks = false) noexcept {
        auto seen = Current().With<Controller>(controller, [&](Controller& value) noexcept {
            return value.LineOfSightTo(target, viewPoint, alternateChecks);
        });
        return seen && seen.Value();
    }

    void SetSkipExtraLosChecks(ObjectHandle controller, bool skip) noexcept {
        (void)Current().With<AiController>(
            controller, [skip](AiController& value) noexcept { value.skipExtraLosChecks = skip; });
    }

    void SetLosFlag(ObjectHandle controller, bool flag) noexcept {
        (void)Current().With<AiController>(
            controller, [flag](AiController& value) noexcept { value.losFlag = flag; });
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

Vec3d LaneOrigin(int lane) noexcept {
    return Vec3d(0.0, LaneSpacing * lane, LaneHeight);
}

Vec3d LaneTarget(int lane, double distance = TargetDistance) noexcept {
    return Vec3d(distance, LaneSpacing * lane, LaneHeight);
}

void SetTeam(World& world, ObjectHandle controller, uint8 team) noexcept {
    (void)world.With<AiController>(controller, [team](AiController& value) noexcept {
        value.SetTeamId(GenericTeamId::FromId(team));
    });
}

} // namespace

// 9.2절: 기본 판정(다르면 Hostile·같으면 Friendly·NoTeam끼리 Friendly), 판정 함수 바꾸기·되돌리기,
// 빈 판정 Neutral, Actor 판정(agent가 아니거나 죽은 대상 Neutral), interface 찾기.
TEST(GenericTeamId_Attitude) {
    const GenericTeamId red = GenericTeamId::FromId(RedTeam);
    const GenericTeamId blue = GenericTeamId::FromId(BlueTeam);
    CHECK(GenericTeamId().teamId == GenericTeamId::NoTeamId);
    CHECK(GenericTeamId::Attitude(red, blue) == TeamAttitude::Hostile);
    CHECK(GenericTeamId::Attitude(red, red) == TeamAttitude::Friendly);
    CHECK(GenericTeamId::Attitude(GenericTeamId::NoTeam(), GenericTeamId::NoTeam()) ==
          TeamAttitude::Friendly);
    GenericTeamId::SetAttitudeSolver(&AllNeutralAttitude);
    CHECK(GenericTeamId::Attitude(red, blue) == TeamAttitude::Neutral);
    GenericTeamId::SetAttitudeSolver(nullptr);
    CHECK(GenericTeamId::Attitude(red, red) == TeamAttitude::Neutral);
    GenericTeamId::ResetAttitudeSolver();
    CHECK(GenericTeamId::Attitude(red, blue) == TeamAttitude::Hostile);

    SightFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto first = world.SpawnActor<AiController>();
    auto second = world.SpawnActor<AiController>();
    auto third = world.SpawnActor<AiController>();
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(third);
    SetTeam(world, first.Value(), RedTeam);
    SetTeam(world, second.Value(), BlueTeam);
    SetTeam(world, third.Value(), RedTeam);
    const ObjectHandle block = fixture.Block(Vec3d(0.0, 0.0, -LaneHeight), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(!block.IsNull());

    CHECK(GenericTeamId::TeamIdentifier(world, first.Value()) == red);
    CHECK(GenericTeamId::TeamIdentifier(world, block) == GenericTeamId::NoTeam());
    CHECK(GenericTeamId::TeamIdentifier(world, ObjectHandle()) == GenericTeamId::NoTeam());
    CHECK(GenericTeamId::Attitude(world, first.Value(), second.Value()) == TeamAttitude::Hostile);
    CHECK(GenericTeamId::Attitude(world, first.Value(), third.Value()) == TeamAttitude::Friendly);
    // 대상이 agent가 아니면 Neutral, 묻는 쪽이 agent가 아니면 Neutral(UE).
    CHECK(GenericTeamId::Attitude(world, first.Value(), block) == TeamAttitude::Neutral);
    CHECK(GenericTeamId::Attitude(world, block, first.Value()) == TeamAttitude::Neutral);
    CHECK(GenericTeamId::Attitude(world, first.Value(), ObjectHandle()) == TeamAttitude::Neutral);

    // interface로 찾는다.
    auto borrow = world.Resolve<Object>(second.Value());
    REQUIRE(borrow);
    auto agent = ObjectCast<IGenericTeamAgent>(borrow.Value());
    REQUIRE(agent);
    REQUIRE(agent.Value() != nullptr);
    CHECK(agent.Value()->TeamId() == blue);
}

// 9.3절: Actor·Pawn·Controller(Pawn 있음·없음) 눈 시점, TargetLocation, Velocity.
TEST(Actor_EyesViewPointTargetVelocity) {
    SightFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d blockAt(100.0, 200.0, 300.0);
    const ObjectHandle block = fixture.Block(blockAt, Vec3d(5.0, 5.0, 5.0));
    REQUIRE(!block.IsNull());
    const Vec3d velocity(10.0, -20.0, 30.0);
    (void)world.With<Actor>(block, [&](Actor& actor) noexcept {
        (void)world.With<SceneComponent>(
            actor.RootComponent(),
            [&](SceneComponent& scene) noexcept { scene.SetComponentVelocity(velocity); });
    });

    Vec3d eye;
    Vec3d target;
    Vec3d actorVelocity;
    Rotator<double> facing(1.0, 2.0, 3.0);
    auto actorView = world.With<Actor>(block, [&](Actor& actor) noexcept {
        target = actor.TargetLocation(ObjectHandle());
        actorVelocity = actor.Velocity();
        return actor.ActorEyesViewPoint(eye, facing);
    });
    REQUIRE(actorView);
    CHECK(actorView.Value());
    CHECK(NearVector(target, blockAt));
    CHECK(NearVector(actorVelocity, velocity));
    CHECK(NearVector(eye, blockAt));
    CHECK(Near(facing.yaw, 0.0));

    const ObjectHandle controller = fixture.Observer<Controller>(LaneOrigin(0));
    REQUIRE(!controller.IsNull());
    const Rotator<double> control(0.0, 45.0, 0.0);
    ObjectHandle pawn;
    (void)world.With<Controller>(controller, [&](Controller& value) noexcept {
        value.SetControlRotation(control);
        pawn = value.PawnHandle();
    });
    auto pawnView = world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        Vec3d pawnEye;
        Rotator<double> pawnFacing;
        const bool viewed = value.ActorEyesViewPoint(pawnEye, pawnFacing);
        CHECK(NearVector(pawnEye, LaneOrigin(0) + Vec3d(0.0, 0.0, value.EyeHeight())));
        CHECK(Near(pawnFacing.yaw, control.yaw));
        return viewed;
    });
    REQUIRE(pawnView);
    CHECK(pawnView.Value());

    auto controllerView = world.With<Controller>(controller, [&](Controller& value) noexcept {
        Vec3d controllerEye;
        Rotator<double> controllerFacing;
        const bool viewed = value.ActorEyesViewPoint(controllerEye, controllerFacing);
        CHECK(Near(controllerEye.z, LaneHeight + Pawn::DefaultBaseEyeHeight));
        return viewed;
    });
    REQUIRE(controllerView);
    CHECK(controllerView.Value());

    // Pawn 없는 Controller는 시점이 없고 출력을 건드리지 않는다.
    auto bare = world.SpawnActor<Controller>();
    REQUIRE(bare);
    const Vec3d untouched(7.0, 8.0, 9.0);
    auto bareView = world.With<Controller>(bare.Value(), [&](Controller& value) noexcept {
        Vec3d bareEye = untouched;
        Rotator<double> bareFacing;
        const bool viewed = value.ActorEyesViewPoint(bareEye, bareFacing);
        CHECK(NearVector(bareEye, untouched));
        return viewed;
    });
    REQUIRE(bareView);
    CHECK(!bareView.Value());
}

// 9.4절: 막힘 없음, 모두 가린 벽, 낮은 벽(머리 trace), Pawn·capsule 아닌 대상, 먼 거리 상한,
// AiController 옆 점(skipExtraLosChecks), 시점 없음·주어진 시점.
TEST(Controller_LineOfSightTo) {
    SightFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();

    // 기반 Controller는 줄 0–4, AiController는 같은 배치를 줄 10–13에 둔다(관찰자 capsule이 겹치지
    // 않게).
    struct LaneSetup {
        ObjectHandle controller;
        ObjectHandle target;
    };

    auto openLane = [&](int lane, bool ai) noexcept {
        LaneSetup setup;
        setup.controller = ai ? fixture.Observer<AiController>(LaneOrigin(lane))
                              : fixture.Observer<Controller>(LaneOrigin(lane));
        setup.target = fixture.Character(LaneTarget(lane));
        return setup;
    };

    auto tallLane = [&](int lane, bool ai) noexcept {
        LaneSetup setup = openLane(lane, ai);
        CHECK(!fixture.TallWall(WallX, LaneSpacing * lane).IsNull());
        return setup;
    };

    auto lowLane = [&](int lane, bool ai) noexcept {
        LaneSetup setup = openLane(lane, ai);
        CHECK(!fixture.Wall(WallX, LaneSpacing * lane, LowWallBottom, LowWallTop, WallHalfWidth)
                   .IsNull());
        return setup;
    };

    auto pillarLane = [&](int lane, bool ai) noexcept {
        LaneSetup setup = openLane(lane, ai);
        CHECK(!fixture
                   .Block(Vec3d(WallX, LaneSpacing * lane, LaneHeight),
                          Vec3d(WallHalfThickness, PillarHalfWidth, TallWallHalfHeight))
                   .IsNull());
        return setup;
    };

    // 막힘 없음.
    const LaneSetup open = openLane(0, false);
    const LaneSetup aiOpen = openLane(10, true);
    REQUIRE(!open.controller.IsNull());
    REQUIRE(!open.target.IsNull());
    REQUIRE(!aiOpen.controller.IsNull());
    CHECK(fixture.Sees(open.controller, open.target));
    CHECK(fixture.Sees(aiOpen.controller, aiOpen.target));
    CHECK(!fixture.Sees(open.controller, ObjectHandle()));

    // 모두 가린 벽.
    const LaneSetup tall = tallLane(1, false);
    const LaneSetup aiTall = tallLane(11, true);
    CHECK(!fixture.Sees(tall.controller, tall.target));
    CHECK(!fixture.Sees(aiTall.controller, aiTall.target));

    // 낮은 벽: 중심선은 막히고 머리선은 지나간다(Pawn 대상). Pawn도 capsule root도 아닌 상자 대상은
    // 머리를 보지 않는다.
    const LaneSetup low = lowLane(2, false);
    const LaneSetup aiLow = lowLane(12, true);
    CHECK(fixture.Sees(low.controller, low.target));
    CHECK(fixture.Sees(aiLow.controller, aiLow.target));
    const ObjectHandle lowBox =
        fixture.Block(LaneTarget(2) + Vec3d(0.0, 100.0, 0.0), Vec3d(30.0, 30.0, 80.0));
    REQUIRE(!lowBox.IsNull());
    CHECK(!fixture.Sees(low.controller, lowBox));

    // 기둥: 중심·머리는 막히고 옆 점은 보인다. AiController는 skipExtraLosChecks를 끄면 본다.
    const LaneSetup pillar = pillarLane(3, false);
    const LaneSetup aiPillar = pillarLane(13, true);
    CHECK(!fixture.Sees(pillar.controller, pillar.target));
    CHECK(!fixture.Sees(aiPillar.controller, aiPillar.target));
    fixture.SetSkipExtraLosChecks(aiPillar.controller, false);
    CHECK(fixture.Sees(aiPillar.controller, aiPillar.target));

    // alternateChecks: losFlag가 거짓이면 머리만 보고 옆 점은 보지 않는다(기둥은 거짓). 참이면
    // 머리를 건너뛰고 옆 점을 본다(기둥은 참, 낮은 벽은 머리를 보지 않아 거짓).
    constexpr bool Alternate = true;
    CHECK(!fixture.Sees(aiPillar.controller, aiPillar.target, {}, Alternate));
    fixture.SetLosFlag(aiPillar.controller, true);
    CHECK(fixture.Sees(aiPillar.controller, aiPillar.target, {}, Alternate));
    CHECK(fixture.Sees(aiLow.controller, aiLow.target, {}, Alternate));
    fixture.SetLosFlag(aiLow.controller, true);
    fixture.SetSkipExtraLosChecks(aiLow.controller, false);
    CHECK(!fixture.Sees(aiLow.controller, aiLow.target, {}, Alternate));
    CHECK(fixture.Sees(aiLow.controller, aiLow.target));

    // FarSightThreshold 너머 Pawn은 머리를 보지 않는다.
    const ObjectHandle farSeer = fixture.Observer<Controller>(LaneOrigin(4));
    const ObjectHandle farTarget = fixture.Character(LaneTarget(4, FarTargetDistance));
    REQUIRE(!fixture.Wall(FarWallX, LaneSpacing * 4, LowWallBottom, LowWallTop, WallHalfWidth)
                 .IsNull());
    CHECK(!fixture.Sees(farSeer, farTarget));

    // Pawn 없는 Controller: 시점이 없으면 거짓, 주어진 시점이면 그 점에서 본다(관찰자 capsule을
    // 비켜 옆에서 본다 — 다른 Pawn capsule은 Visibility를 막는다).
    auto bare = world.SpawnActor<Controller>();
    REQUIRE(bare);
    CHECK(!fixture.Sees(bare.Value(), open.target));
    CHECK(fixture.Sees(bare.Value(), open.target, LaneOrigin(0) + Vec3d(0.0, -100.0, 0.0)));
    CHECK(!fixture.Sees(bare.Value(), tall.target, LaneOrigin(1) + Vec3d(0.0, -100.0, 0.0)));
}

// 9.5절: Started는 Actor가 시작한 frame에, Ending은 정리 때 한 번씩. 끈 뒤에는 오지 않는다.
TEST(World_ActorPlayObserver) {
    SightFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    PlayRecord record;
    world.SetActorPlayObserver(&RecordPlay, &record);
    CHECK(world.CurrentActorPlayObserver() == &RecordPlay);

    const ObjectHandle block = fixture.Block(Vec3d(0.0, 0.0, -LaneHeight), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(!block.IsNull());
    CHECK(record.CountOf(block, ActorPlayChange::Started) == 0);
    fixture.Frames(1);
    CHECK(record.CountOf(block, ActorPlayChange::Started) == 1);
    CHECK(record.CountOf(block, ActorPlayChange::Ending) == 0);

    REQUIRE(world.DestroyActor(block));
    fixture.Frames(1);
    CHECK(record.CountOf(block, ActorPlayChange::Started) == 1);
    CHECK(record.CountOf(block, ActorPlayChange::Ending) == 1);

    world.SetActorPlayObserver(nullptr, nullptr);
    const usize before = record.count;
    const ObjectHandle later = fixture.Block(Vec3d(0.0, 0.0, -LaneHeight), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(!later.IsNull());
    fixture.Frames(1);
    REQUIRE(world.DestroyActor(later));
    fixture.Frames(1);
    CHECK(record.count == before);
}

// 9.6절: perception component handle(interface로 찾기, 바꾸기), team 바꾸기.
TEST(AiController_PerceptionLink) {
    SightFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    const ObjectHandle first = fixture.Block(Vec3d(0.0, 0.0, -LaneHeight), Vec3d(1.0, 1.0, 1.0));
    const ObjectHandle second = fixture.Block(Vec3d(10.0, 0.0, -LaneHeight), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    auto listenerOf = [&]() noexcept {
        ObjectHandle found;
        auto borrow = world.Resolve<Object>(ai.Value());
        if (borrow) {
            auto listener = ObjectCast<IAiPerceptionListener>(borrow.Value());
            if (listener && listener.Value() != nullptr) {
                found = listener.Value()->PerceptionComponent();
            }
        }

        return found;
    };

    CHECK(listenerOf().IsNull());
    (void)world.With<AiController>(
        ai.Value(), [&](AiController& value) noexcept { value.SetPerceptionComponent(first); });
    CHECK(listenerOf() == first);
    // 다른 것으로 바꾸면 경고 뒤 바뀐다(UE).
    (void)world.With<AiController>(
        ai.Value(), [&](AiController& value) noexcept { value.SetPerceptionComponent(second); });
    CHECK(listenerOf() == second);

    auto team = world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        const GenericTeamId before = value.TeamId();
        value.SetTeamId(GenericTeamId::FromId(RedTeam));
        return before == GenericTeamId::NoTeam() &&
               value.TeamId() == GenericTeamId::FromId(RedTeam);
    });
    REQUIRE(team);
    CHECK(team.Value());
}

} // namespace rocks::gameplay_controller_sight_tests_file
