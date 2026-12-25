#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigSight.generated.h>
#include <Ai/Perception/AiSenseConfigSight.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Ai/Perception/AiSightCone.h>
#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <AiTestFixtures/TestSightTargetActor.generated.h>
#include <AiTestFixtures/TestSightTargetActor.h>
#include <AiTestFixtures/TestTeamPawn.generated.h>
#include <AiTestFixtures/TestTeamPawn.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// sight 감각 시험이다(Docs/Design/AiRuntime 9.14절, AI5c). GameInstance World에
// PhysicsWorldSubsystem과 AiPerceptionSystem을 넣는다. 관찰자는 원점에서 +X를 본다(Pawn 회전 0 →
// control rotation 0). 시험마다 관찰자를 y로 멀리 떼어 서로의 대상이 시야 반경(3000) 밖이게 한다.
namespace rocks::ai_sight_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-3;
constexpr uint8 HomeTeam = 1;
constexpr uint8 EnemyTeam = 2;
// 다른 관찰자를 떼어 놓는 y 간격(cm — 놓치는 반경 3500보다 넉넉하다).
constexpr double ObserverSpacing = 20000.0;
// 감지에 넉넉한 frame 수(등록 → 갱신 → 자극 처리).
constexpr int SettleFrames = 3;
// 중요도 낮은(먼) 질의가 나이로 앞설 때까지의 frame 수다(UE 점수 = 나이 + 중요도 — 가까운
// 대상을 매 갱신 다시 보므로 먼 대상은 나이가 중요도 차(약 11)를 넘어야 처리된다).
constexpr int StarvationFrames = 30;
// 예산 시험 대상 수와 sight trace 상한(기본 설정).
constexpr int BudgetTargets = 10;
constexpr usize DefaultMaxTraces = 6;
// 계속 보이는 동안 통지가 없음을 볼 frame 수다.
constexpr int SteadyFrames = 30;
// 기본 놓치는 반경(cm)과 범위 밖 목록으로 보내는 배율이다(중요도 0은 약 1.095배 — 넉넉히 1.2배).
constexpr double DefaultLoseRadius = 3500.0;
constexpr double OutOfRangeScale = 1.2;

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= Tolerance;
}

// Visibility를 막는 상자 Actor다(벽).
class SightWallActor final : public Actor {
    ROCKS_NATIVE_TYPE(SightWallActor, Actor, 0x7a3d1c95e2b04f86ull, 0x1e6f84b2c9d35a07ull)

public:
    explicit SightWallActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

Result<void> RegisterSightTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<SightWallActor>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterSightFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::AiTestFixtures::RegisterModuleTypes(modules);
}

struct Observer {
    ObjectHandle controller;
    ObjectHandle pawn;
    ObjectHandle perception;
};

struct SightWorld {
    SightWorld() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "SightPerception";
        subsystems[0] = PhysicsWorldSubsystem::Type();
        subsystems[1] = AiPerceptionSystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 2);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterSightTypes;
        config.registerModuleTypes = &RegisterSightFixtureTypes;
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

    ~SightWorld() {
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

    AiPerceptionSystem& System() noexcept {
        return *Current().GetSubsystem<AiPerceptionSystem>();
    }

    AiSenseSight* Sight() noexcept {
        return System().InstantiatedSense<AiSenseSight>();
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(engine->RunFrame());
        }
    }

    // T(Actor 파생)를 at에 root SceneComponent로 놓는다. prepare(T&)는 끝내기 전에 부른다.
    template <class T, class Prepare>
    ObjectHandle Place(const Vec3d& at, Prepare&& prepare) noexcept {
        World& world = Current();
        auto actor = world.SpawnActorDeferred<T>();
        if (!actor) {
            return {};
        }

        auto root = world.AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        (void)world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            (void)scene.SetRelativeLocation(at);
        });
        auto rooted = world.With<T>(actor.Value(), [&](T& value) noexcept {
            prepare(value);
            return value.SetRootComponent(root.Value());
        });
        if (!rooted || !world.FinishSpawning(actor.Value())) {
            return {};
        }

        return actor.Value();
    }

    ObjectHandle NeutralPawn(const Vec3d& at) noexcept {
        return Place<Pawn>(at, [](Pawn&) noexcept {});
    }

    ObjectHandle TeamPawn(const Vec3d& at, uint8 team) noexcept {
        return Place<ai_fixture::TestTeamPawn>(at, [team](ai_fixture::TestTeamPawn& pawn) noexcept {
            pawn.SetTeamId(GenericTeamId::FromId(team));
        });
    }

    // Visibility를 막는 정적 상자 벽이다.
    ObjectHandle Wall(const Vec3d& at, const Vec3d& halfExtent) noexcept {
        return Box<SightWallActor>(at, halfExtent);
    }

    // root가 Visibility를 막는 상자인 Pawn이다.
    ObjectHandle SolidPawn(const Vec3d& at) noexcept {
        return Box<Pawn>(at, Vec3d(50.0, 50.0, 50.0));
    }

    template <class T>
    ObjectHandle Box(const Vec3d& at, const Vec3d& halfExtent) noexcept {
        World& world = Current();
        auto actor = world.SpawnActorDeferred<T>();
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

    // team의 AI가 at의 Pawn(회전 0 — +X를 본다)을 조종하고 sight 설정 config를 가진다.
    Observer ObserverAt(const Vec3d& at, const AiSenseConfigSight& sight) noexcept {
        World& world = Current();
        Observer made;
        made.pawn = NeutralPawn(at);
        auto controller = world.SpawnActorDeferred<AiController>();
        if (made.pawn.IsNull() || !controller) {
            return {};
        }

        made.controller = controller.Value();
        auto perception = world.AddComponent<AiPerceptionComponent>(made.controller);
        if (!perception) {
            return {};
        }

        made.perception = perception.Value();
        (void)world.With<AiPerceptionComponent>(
            made.perception,
            [&](AiPerceptionComponent& value) noexcept { CHECK(value.ConfigureSense(sight)); });
        (void)world.With<AiController>(made.controller, [](AiController& value) noexcept {
            value.SetTeamId(GenericTeamId::FromId(HomeTeam));
        });
        if (!world.FinishSpawning(made.controller)) {
            return {};
        }

        auto possessed = world.With<Controller>(
            made.controller, [&](Controller& value) noexcept { return value.Possess(made.pawn); });
        return possessed ? made : Observer{};
    }

    void Relocate(ObjectHandle actor, const Vec3d& to) noexcept {
        World& world = Current();
        (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
            (void)world.With<SceneComponent>(
                value.RootComponent(),
                [&](SceneComponent& scene) noexcept { (void)scene.SetRelativeLocation(to); });
        });
    }

    // perception이 target을 지금 보는지다(sight 자극이 감지 중).
    bool Sees(ObjectHandle perception, ObjectHandle target) noexcept {
        const AiSenseId sight = System().SenseIdOf(AiSenseSight::SenseTypeName);
        auto seen = Current().With<AiPerceptionComponent>(
            perception, [&](AiPerceptionComponent& value) noexcept {
                const AiActorPerceptionInfo* info = value.ActorInfo(target);
                return info != nullptr && info->IsSenseActive(sight);
            });
        return seen && seen.Value();
    }

    bool Knows(ObjectHandle perception, ObjectHandle target) noexcept {
        auto known = Current().With<AiPerceptionComponent>(
            perception, [&](AiPerceptionComponent& value) noexcept {
                return value.ActorInfo(target) != nullptr;
            });
        return known && known.Value();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[2];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 한 대상의 TargetPerceptionUpdated 수를 센다.
struct TargetNotices {
    ObjectHandle target;
    int updates = 0;
};

bool CountTargetNotices(SightWorld& world, ObjectHandle perception, TargetNotices& notices,
                        const void* owner) noexcept {
    auto added = world.Current().With<AiPerceptionComponent>(
        perception, [&](AiPerceptionComponent& value) noexcept {
            return value.AddObserver(
                owner, AiPerceptionObserver::CreateLambda(
                           [&notices](const AiPerceptionComponent&,
                                      const AiPerceptionNotice& notice) noexcept {
                               if (notice.kind == AiPerceptionNoticeKind::TargetPerceptionUpdated &&
                                   notice.target == notices.target) {
                                   ++notices.updates;
                               }
                           }));
        });
    return added && added.Value();
}

AiSenseConfigSight NeutralSight() noexcept {
    AiSenseConfigSight sight;
    sight.detectionByAffiliation.detectNeutrals = true;
    return sight;
}

Vec3d ObserverOrigin(int index) noexcept {
    return Vec3d(0.0, ObserverSpacing * index, 0.0);
}

} // namespace

// 9.14절 원뿔(UE CheckIsTargetInSightCone): 반경·near clipping·반각·뒤로 민 꼭짓점·같은 점.
TEST(AiSightCone_Check) {
    const Vec3d forward(1.0, 0.0, 0.0);
    const float far = 1000.0f * 1000.0f;
    const float halfAngle90 = 0.0f;
    CHECK(AiSightCone::IsTargetInSightCone(Vec3d(), forward, halfAngle90, 0.0f, 0.0f, far,
                                           Vec3d(500.0, 0.0, 0.0)));
    CHECK(!AiSightCone::IsTargetInSightCone(Vec3d(), forward, halfAngle90, 0.0f, 0.0f, far,
                                            Vec3d(1500.0, 0.0, 0.0)));
    CHECK(!AiSightCone::IsTargetInSightCone(Vec3d(), forward, halfAngle90, 0.0f, 0.0f, far,
                                            Vec3d(-500.0, 0.0, 0.0)));
    CHECK(!AiSightCone::IsTargetInSightCone(Vec3d(), forward, halfAngle90, 0.0f, 300.0f * 300.0f,
                                            far, Vec3d(200.0, 0.0, 0.0)));
    // 꼭짓점을 500 뒤로 밀면 뒤쪽 100도 앞이다.
    CHECK(AiSightCone::IsTargetInSightCone(Vec3d(), forward, halfAngle90, 500.0f, 0.0f, far,
                                           Vec3d(-100.0, 0.0, 0.0)));
    CHECK(
        AiSightCone::IsTargetInSightCone(Vec3d(), forward, halfAngle90, 0.0f, 0.0f, far, Vec3d()));
}

// 9.14절: 반경·놓치는 반경·반각·near clipping·뒤로 민 꼭짓점·소속(중립·적·아군).
TEST(AiSenseSight_Basic) {
    SightWorld world;
    REQUIRE(world.Start());
    AiSenseConfigSight narrow = NeutralSight();
    narrow.peripheralVisionAngleDegrees = 30.0f;
    narrow.nearClippingRadius = 500.0f;
    AiSenseConfigSight backed = NeutralSight();
    backed.pointOfViewBackwardOffset = 500.0f;
    const Observer wide = world.ObserverAt(ObserverOrigin(0), NeutralSight());
    const Observer slim = world.ObserverAt(ObserverOrigin(1), narrow);
    const Observer back = world.ObserverAt(ObserverOrigin(-1), backed);
    REQUIRE(!wide.perception.IsNull());
    REQUIRE(!slim.perception.IsNull());
    REQUIRE(!back.perception.IsNull());

    const ObjectHandle front = world.NeutralPawn(Vec3d(1000.0, 0.0, 0.0));
    const ObjectHandle behind = world.NeutralPawn(Vec3d(-1000.0, 0.0, 0.0));
    const ObjectHandle far = world.NeutralPawn(Vec3d(4000.0, 0.0, 0.0));
    const ObjectHandle side = world.NeutralPawn(Vec3d(1000.0, 1000.0, 0.0));
    const ObjectHandle enemy = world.TeamPawn(Vec3d(1500.0, 500.0, 0.0), EnemyTeam);
    const ObjectHandle friendly = world.TeamPawn(Vec3d(1500.0, -500.0, 0.0), HomeTeam);
    const ObjectHandle slimSide = world.NeutralPawn(ObserverOrigin(1) + Vec3d(1000.0, 1000.0, 0.0));
    const ObjectHandle slimNear = world.NeutralPawn(ObserverOrigin(1) + Vec3d(300.0, 0.0, 0.0));
    const ObjectHandle slimFront = world.NeutralPawn(ObserverOrigin(1) + Vec3d(1000.0, 0.0, 0.0));
    const ObjectHandle backBehind = world.NeutralPawn(ObserverOrigin(-1) + Vec3d(-100.0, 0.0, 0.0));
    world.Frames(SettleFrames);
    REQUIRE(world.Sight() != nullptr);

    CHECK(world.Sees(wide.perception, front));
    CHECK(!world.Sees(wide.perception, behind));
    CHECK(!world.Sees(wide.perception, far));
    CHECK(world.Sees(wide.perception, side));
    CHECK(world.Sees(wide.perception, enemy));
    CHECK(!world.Knows(wide.perception, friendly));
    CHECK(!world.Knows(wide.perception, wide.pawn));
    CHECK(!world.Sees(slim.perception, slimSide));
    CHECK(!world.Sees(slim.perception, slimNear));
    CHECK(world.Sees(slim.perception, slimFront));
    CHECK(world.Sees(back.perception, backBehind));
    CHECK(!world.Sees(wide.perception, backBehind));

    // 이미 본 대상은 놓치는 반경(3500)까지 보고, 넘으면 실패 자극으로 놓친다.
    world.Relocate(front, Vec3d(3200.0, 0.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(world.Sees(wide.perception, front));
    world.Relocate(front, Vec3d(3600.0, 0.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(!world.Sees(wide.perception, front));
    CHECK(world.Knows(wide.perception, front));
    // 처음 보는 대상은 3000까지다.
    world.Relocate(far, Vec3d(3200.0, 100.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(!world.Sees(wide.perception, far));
}

// 9.14절 sight는 바뀔 때만 알린다(OnPerceptionChange): 처음 볼 때 한 번, 보이는 동안 없음, 놓칠 때
// 한 번, 다시 볼 때 한 번. 범위 밖(중요도 0)으로 가면 범위 밖 목록으로 옮겨지고 돌아오면 다시
// 범위 안 목록에서 본다.
TEST(AiSenseSight_NoticesOnChangeAndRange) {
    SightWorld world;
    REQUIRE(world.Start());
    const Observer observer = world.ObserverAt(Vec3d(), NeutralSight());
    REQUIRE(!observer.perception.IsNull());
    const Vec3d near(1000.0, 0.0, 0.0);
    TargetNotices notices;
    notices.target = world.NeutralPawn(near);
    REQUIRE(!notices.target.IsNull());
    const int owner = 0;
    REQUIRE(CountTargetNotices(world, observer.perception, notices, &owner));
    world.Frames(SettleFrames);
    REQUIRE(world.Sees(observer.perception, notices.target));
    CHECK(notices.updates == 1);
    world.Frames(SteadyFrames);
    CHECK(notices.updates == 1);

    AiSenseSight* sight = world.Sight();
    REQUIRE(sight != nullptr);
    const usize outOfRangeBefore = sight->OutOfRangeQueryCount();
    world.Relocate(notices.target, Vec3d(DefaultLoseRadius * OutOfRangeScale, 0.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(!world.Sees(observer.perception, notices.target));
    CHECK(notices.updates == 2);
    CHECK(sight->OutOfRangeQueryCount() == outOfRangeBefore + 1);

    // 돌아오면 범위 밖 목록에서 다시 범위 안으로 옮겨져 본다.
    world.Relocate(notices.target, near);
    world.Frames(StarvationFrames);
    CHECK(world.Sees(observer.perception, notices.target));
    CHECK(notices.updates == 3);
    CHECK(sight->OutOfRangeQueryCount() == outOfRangeBefore);
}

// 9.14절 trace: 벽이 가리면 안 보이고, 벽을 치우면 본다. 대상 자신의 충돌은 막지 않는다(IsOwnedBy).
TEST(AiSenseSight_Obstruction) {
    SightWorld world;
    REQUIRE(world.Start());
    const Observer observer = world.ObserverAt(Vec3d(), NeutralSight());
    REQUIRE(!observer.perception.IsNull());
    const ObjectHandle target = world.NeutralPawn(Vec3d(1000.0, 0.0, 0.0));
    const ObjectHandle wall = world.Wall(Vec3d(500.0, 0.0, 0.0), Vec3d(10.0, 100.0, 500.0));
    // 대상의 root가 Visibility를 막는 상자여도 대상 자신이라 보인다.
    const ObjectHandle solid = world.SolidPawn(Vec3d(1000.0, 400.0, 0.0));
    REQUIRE(!target.IsNull());
    REQUIRE(!wall.IsNull());
    REQUIRE(!solid.IsNull());
    world.Frames(SettleFrames);
    CHECK(!world.Sees(observer.perception, target));
    CHECK(world.Sees(observer.perception, solid));

    REQUIRE(world.Current().DestroyActor(wall));
    world.Frames(SettleFrames);
    CHECK(world.Sees(observer.perception, target));
}

// 가린 Actor의 소유 사슬이 고리여도 판정이 끝난다. 복제로 받은 소유자들의 순서가 엇갈리면 잠깐
// 이렇게 된다(엔진 런타임 44.13절). 대상이 소유한 Actor는 가리지 않는다.
TEST(AiSenseSight_OwnerChainOfTheBlocker) {
    SightWorld world;
    REQUIRE(world.Start());
    const Observer observer = world.ObserverAt(Vec3d(), NeutralSight());
    REQUIRE(!observer.perception.IsNull());
    const ObjectHandle target = world.NeutralPawn(Vec3d(1000.0, 0.0, 0.0));
    const ObjectHandle wall = world.Wall(Vec3d(500.0, 0.0, 0.0), Vec3d(10.0, 100.0, 500.0));
    const ObjectHandle other = world.NeutralPawn(Vec3d(-5000.0, 0.0, 0.0));
    REQUIRE(!target.IsNull() && !wall.IsNull() && !other.IsNull());
    // 복제가 쓰는 길이다(SetOwner의 고리 검사를 거치지 않는다).
    const auto receive = [&](ObjectHandle actor, ObjectHandle owner) noexcept {
        World& current = world.Current();
        auto lease = world.engine->Types().Acquire(ObjectTypeIdOf<Actor>());
        PropertyPathBuffer path;
        FieldValue value(world.allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = owner;
        return lease && ParsePropertyPath(lease.Value(), "owner", path) &&
               PathWrite(current.Objects(), current.Access(), actor, path.View(), value);
    };
    REQUIRE(receive(wall, other));
    REQUIRE(receive(other, wall));
    world.Frames(SettleFrames);
    CHECK(!world.Sees(observer.perception, target));

    REQUIRE(receive(other, target));
    world.Frames(SettleFrames);
    CHECK(world.Sees(observer.perception, target));
}

// 9.14절 예산: 한 갱신의 trace는 sightMaxTracesPerTick(6)까지이고 나머지는 나이가 쌓인 뒤 처리된다.
// 중요도 0인 먼 대상은 범위 밖 목록이다.
TEST(AiSenseSight_Budget) {
    SightWorld world;
    REQUIRE(world.Start());
    ObjectHandle targets[BudgetTargets];
    for (int index = 0; index < BudgetTargets; ++index) {
        targets[index] = world.NeutralPawn(Vec3d(500.0 + 100.0 * index, 50.0 * index, 0.0));
        REQUIRE(!targets[index].IsNull());
    }

    const ObjectHandle distant = world.NeutralPawn(Vec3d(5000.0, 0.0, 0.0));
    REQUIRE(!distant.IsNull());
    // 대상이 먼저 시작한 뒤 관찰자를 만든다(감각을 만들 때 Playing Pawn을 한 번에 등록한다).
    world.Frames(1);
    const Observer observer = world.ObserverAt(Vec3d(), NeutralSight());
    REQUIRE(!observer.perception.IsNull());
    world.Frames(1);
    AiSenseSight* sight = world.Sight();
    REQUIRE(sight != nullptr);
    CHECK(sight->LastTraceCount() == DefaultMaxTraces);
    // 원뿔 밖 질의(맵의 기본 Pawn 등)는 trace 없이 처리되므로 처리 수는 trace 수 이상이다.
    CHECK(sight->LastProcessedQueries() >= DefaultMaxTraces);
    CHECK(sight->OutOfRangeQueryCount() >= 1);
    int seen = 0;
    for (const ObjectHandle target : targets) {
        seen += world.Sees(observer.perception, target) ? 1 : 0;
    }

    CHECK(seen == static_cast<int>(DefaultMaxTraces));
    world.Frames(StarvationFrames);
    seen = 0;
    for (const ObjectHandle target : targets) {
        seen += world.Sees(observer.perception, target) ? 1 : 0;
    }

    CHECK(seen == BudgetTargets);
    CHECK(!world.Sees(observer.perception, distant));
}

// 9.14절: 마지막 본 위치 자동 성공, IAiSightTarget(답·본 위치·세기·userData), 잊으면 다시 본다,
// 대상 Actor가 끝나면 원천에서 풀리고 정보가 지워진다.
TEST(AiSenseSight_AutoSuccessInterfaceAndRelease) {
    SightWorld world;
    REQUIRE(world.Start());
    AiSenseConfigSight automatic = NeutralSight();
    automatic.autoSuccessRangeFromLastSeenLocation = 500.0f;
    const Observer observer = world.ObserverAt(Vec3d(), automatic);
    const Observer judged = world.ObserverAt(ObserverOrigin(1), NeutralSight());
    REQUIRE(!observer.perception.IsNull());
    REQUIRE(!judged.perception.IsNull());
    const ObjectHandle runner = world.NeutralPawn(Vec3d(200.0, 0.0, 0.0));
    REQUIRE(!runner.IsNull());
    const Vec3d judgedAt = ObserverOrigin(1) + Vec3d(1000.0, 0.0, 0.0);
    const ObjectHandle target = world.Place<ai_fixture::TestSightTargetActor>(
        judgedAt, [](ai_fixture::TestSightTargetActor& value) noexcept {
            value.seenOffset = Vec3d(0.0, 0.0, 50.0);
            value.answerStrength = 0.5f;
        });
    REQUIRE(!target.IsNull());
    const AiSenseId sightId = world.System().SenseIdOf(AiSenseSight::SenseTypeName);
    REQUIRE(world.System().RegisterSource(sightId, target));
    world.Frames(SettleFrames);
    CHECK(world.Sees(observer.perception, runner));

    // 뒤로 갔어도 마지막 본 위치에서 500 안이면 자동으로 본다.
    world.Relocate(runner, Vec3d(-150.0, 0.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(world.Sees(observer.perception, runner));
    world.Relocate(runner, Vec3d(-1000.0, 0.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(!world.Sees(observer.perception, runner));

    // IAiSightTarget이 답한다: 본 위치·세기를 자극에 쓴다.
    CHECK(world.Sees(judged.perception, target));
    auto stimulus = world.Current().With<AiPerceptionComponent>(
        judged.perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* info = value.ActorInfo(target);
            return info != nullptr && Near(info->StimulusLocation(sightId).z, judgedAt.z + 50.0) &&
                   Near(info->lastSensedStimuli[sightId].strength, 0.5);
        });
    REQUIRE(stimulus);
    CHECK(stimulus.Value());
    auto calls = world.Current().With<ai_fixture::TestSightTargetActor>(
        target, [](ai_fixture::TestSightTargetActor& value) noexcept { return value.calls; });
    REQUIRE(calls);
    CHECK(calls.Value() > 0);
    (void)world.Current().With<ai_fixture::TestSightTargetActor>(
        target, [](ai_fixture::TestSightTargetActor& value) noexcept {
            value.answer = AiSightVisibility::NotVisible;
        });
    world.Frames(SettleFrames);
    CHECK(!world.Sees(judged.perception, target));
    (void)world.Current().With<ai_fixture::TestSightTargetActor>(
        target, [](ai_fixture::TestSightTargetActor& value) noexcept {
            value.answer = AiSightVisibility::Visible;
        });
    world.Frames(SettleFrames);
    CHECK(world.Sees(judged.perception, target));

    // 잊으면 정보가 빠지고 다음 갱신에 다시 본다.
    (void)world.Current().With<AiPerceptionComponent>(
        judged.perception,
        [&](AiPerceptionComponent& value) noexcept { value.ForgetActor(target); });
    CHECK(!world.Knows(judged.perception, target));
    world.Frames(SettleFrames);
    CHECK(world.Sees(judged.perception, target));

    // 잊으면 마지막 본 위치도 지운다(UE ForgetPreviousResult): 원뿔 밖으로 옮기면 자동 성공 범위
    // 안이어도 보지 않는다.
    const Observer forgetful = world.ObserverAt(ObserverOrigin(2), automatic);
    REQUIRE(!forgetful.perception.IsNull());
    const ObjectHandle walker = world.NeutralPawn(ObserverOrigin(2) + Vec3d(200.0, 0.0, 0.0));
    REQUIRE(!walker.IsNull());
    world.Frames(SettleFrames);
    REQUIRE(world.Sees(forgetful.perception, walker));
    (void)world.Current().With<AiPerceptionComponent>(
        forgetful.perception,
        [&](AiPerceptionComponent& value) noexcept { value.ForgetActor(walker); });
    world.Relocate(walker, ObserverOrigin(2) + Vec3d(-150.0, 0.0, 0.0));
    world.Frames(SettleFrames);
    CHECK(!world.Sees(forgetful.perception, walker));

    // 대상이 끝나면 sight 원천에서 풀리고 정보가 지워진다.
    const usize targetsBefore = world.Sight()->TargetCount();
    REQUIRE(world.Current().DestroyActor(target));
    world.Frames(SettleFrames);
    CHECK(world.Sight()->TargetCount() == targetsBefore - 1);
    CHECK(!world.Knows(judged.perception, target));
}

} // namespace rocks::ai_sight_tests_file
