#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.generated.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfig.generated.h>
#include <Ai/Perception/AiSenseConfigDamage.generated.h>
#include <Ai/Perception/AiSenseConfigDamage.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseConfigPrediction.generated.h>
#include <Ai/Perception/AiSenseConfigPrediction.h>
#include <Ai/Perception/AiSenseConfigTeam.generated.h>
#include <Ai/Perception/AiSenseConfigTeam.h>
#include <Ai/Perception/AiSenseConfigTouch.generated.h>
#include <Ai/Perception/AiSenseConfigTouch.h>
#include <Ai/Perception/AiSenseDamage.h>
#include <Ai/Perception/AiSenseHearing.h>
#include <Ai/Perception/AiSensePrediction.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Ai/Perception/AiSenseTeam.h>
#include <Ai/Perception/AiSenseTouch.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// perception 시스템·컴포넌트 둘·사건 감각 다섯 시험이다(Docs/Design/AiRuntime 9.8–9.13절, AI5b).
// GameInstance World에 AiPerceptionSystem을 넣는다. Pawn은 이동 컴포넌트 없는 기반 Pawn에 root
// SceneComponent를 붙여 frame을 돌려도 움직이지 않는다.
namespace rocks::ai_perception_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-3;
constexpr uint8 HomeTeam = 1;
constexpr uint8 EnemyTeam = 2;
// 내장 감각 수다(Sight·Hearing·Damage·Touch·Team·Prediction).
constexpr usize BuiltInSenseCount = 6;
constexpr float DamageAmount = 10.0f;
// 만료 시험의 maxAge(초)와 그보다 넉넉히 긴 frame 수다.
constexpr float ShortMaxAge = 0.5f;
constexpr int ExpireFrames = 60;
// 감각 종류 표를 가득 채울 이름이다(내장 6 + 26 = MaxAiSenses).
constexpr const char* ExtraSenseNames[] = {
    "Extra00", "Extra01", "Extra02", "Extra03", "Extra04", "Extra05", "Extra06",
    "Extra07", "Extra08", "Extra09", "Extra10", "Extra11", "Extra12", "Extra13",
    "Extra14", "Extra15", "Extra16", "Extra17", "Extra18", "Extra19", "Extra20",
    "Extra21", "Extra22", "Extra23", "Extra24", "Extra25"};

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= Tolerance;
}

// ActorsPerceptionUpdated를 세는 AI Controller다.
class PerceivingAi final : public AiController {
    ROCKS_NATIVE_TYPE(PerceivingAi, AiController, 0x2c7e91a4d05b38f6ull, 0x8f13b6d2e94a0c57ull)

public:
    explicit PerceivingAi(Allocator& allocator) noexcept : AiController(allocator) {
    }

    void ActorsPerceptionUpdated(Span<const ObjectHandle> updatedActors) noexcept override {
        ++updates;
        lastCount = updatedActors.Size();
    }

    int32 updates = 0;
    usize lastCount = 0;
};

Result<void> RegisterPerceptionTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<PerceivingAi>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

// 통지 기록이다.
struct NoticeRecord {
    static constexpr usize MaxNotices = 16;
    AiPerceptionNoticeKind kinds[MaxNotices] = {};
    ObjectHandle targets[MaxNotices];
    usize count = 0;
    usize lastUpdatedCount = 0;

    void OnNotice(const AiPerceptionComponent&, const AiPerceptionNotice& notice) noexcept {
        if (count < MaxNotices) {
            kinds[count] = notice.kind;
            targets[count] = notice.target;
            ++count;
        }

        if (notice.kind == AiPerceptionNoticeKind::PerceptionUpdated) {
            lastUpdatedCount = notice.updatedActors.Size();
        }
    }

    usize CountOf(AiPerceptionNoticeKind kind) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            found += kinds[index] == kind ? 1 : 0;
        }

        return found;
    }
};

struct Listener {
    ObjectHandle controller;
    ObjectHandle pawn;
    ObjectHandle perception;
};

struct PerceptionFixture {
    PerceptionFixture() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "PerceptionField";
        subsystems[0] = AiPerceptionSystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterPerceptionTestTypes;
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

    ~PerceptionFixture() {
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

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(engine->RunFrame());
        }
    }

    Name Intern(StringView text) noexcept {
        NamePool* names = Current().Objects().Names();
        auto name =
            names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
        return name ? name.Value() : Name();
    }

    // root SceneComponent를 가진 기반 Pawn이다(움직이지 않는다).
    ObjectHandle PawnAt(const Vec3d& at) noexcept {
        World& world = Current();
        auto pawn = world.SpawnActorDeferred<Pawn>();
        if (!pawn) {
            return {};
        }

        auto root = world.AddComponent<SceneComponent>(pawn.Value());
        if (!root) {
            return {};
        }

        (void)world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            (void)scene.SetRelativeLocation(at);
        });
        auto rooted = world.With<Actor>(pawn.Value(), [&](Actor& actor) noexcept {
            return actor.SetRootComponent(root.Value());
        });
        if (!rooted || !world.FinishSpawning(pawn.Value())) {
            return {};
        }

        return pawn.Value();
    }

    // team의 AI가 at의 Pawn을 조종하고, configure(AiPerceptionComponent&)로 깨어나기 전에 감각을
    // 설정한 perception component를 가진다.
    template <class Configure>
    Listener ListenerAt(const Vec3d& at, uint8 team, Configure&& configure) noexcept {
        World& world = Current();
        Listener made;
        made.pawn = PawnAt(at);
        auto controller = world.SpawnActorDeferred<PerceivingAi>();
        if (made.pawn.IsNull() || !controller) {
            return {};
        }

        made.controller = controller.Value();
        auto perception = world.AddComponent<AiPerceptionComponent>(made.controller);
        if (!perception) {
            return {};
        }

        made.perception = perception.Value();
        (void)world.With<AiPerceptionComponent>(made.perception, configure);
        (void)world.With<AiController>(made.controller, [team](AiController& value) noexcept {
            value.SetTeamId(GenericTeamId::FromId(team));
        });
        if (!world.FinishSpawning(made.controller)) {
            return {};
        }

        auto possessed = world.With<Controller>(
            made.controller, [&](Controller& value) noexcept { return value.Possess(made.pawn); });
        return possessed ? made : Listener{};
    }

    // team의 AI Controller 하나다(perception 없음 — 사건의 원천).
    ObjectHandle TeamAi(uint8 team) noexcept {
        auto ai = Current().SpawnActor<AiController>();
        if (!ai) {
            return {};
        }

        (void)Current().With<AiController>(ai.Value(), [team](AiController& value) noexcept {
            value.SetTeamId(GenericTeamId::FromId(team));
        });
        return ai.Value();
    }

    template <class Call>
    auto WithPerception(ObjectHandle perception, Call&& call) noexcept {
        return Current().With<AiPerceptionComponent>(perception, static_cast<Call&&>(call));
    }

    bool SenseActive(ObjectHandle perception, ObjectHandle target, StringView sense) noexcept {
        const AiSenseId id = System().SenseIdOf(sense);
        auto active = WithPerception(perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* info = value.ActorInfo(target);
            return info != nullptr && info->IsSenseActive(id);
        });
        return active && active.Value();
    }

    bool Knows(ObjectHandle perception, ObjectHandle target) noexcept {
        auto known = WithPerception(perception, [&](AiPerceptionComponent& value) noexcept {
            return value.ActorInfo(target) != nullptr;
        });
        return known && known.Value();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

void ConfigureHearing(AiPerceptionComponent& perception, float maxAge = 0.0f) noexcept {
    AiSenseConfigHearing hearing;
    hearing.maxAge = maxAge;
    CHECK(perception.ConfigureSense(hearing));
}

} // namespace

// 9.9·9.10절: 내장 감각 0–5, 이름 찾기, 같은 이름 AlreadyExists, 상한 CapacityExceeded,
// instance는 처음 필요할 때 만든다, World 처리기 자리가 이미 쓰이면 AlreadyRegistered.
TEST(AiPerceptionSystem_SenseTypes) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    AiPerceptionSystem& system = fixture.System();
    CHECK(system.SenseTypeCount() == BuiltInSenseCount);
    CHECK(system.SenseIdOf(AiSenseSight::SenseTypeName) == 0);
    CHECK(system.SenseIdOf(AiSenseHearing::SenseTypeName) == 1);
    CHECK(system.SenseIdOf(AiSenseDamage::SenseTypeName) == 2);
    CHECK(system.SenseIdOf(AiSenseTouch::SenseTypeName) == 3);
    CHECK(system.SenseIdOf(AiSenseTeam::SenseTypeName) == 4);
    CHECK(system.SenseIdOf(AiSensePrediction::SenseTypeName) == 5);
    CHECK(system.SenseIdOf(StringView("hearing")) == 1);
    CHECK(system.SenseIdOf(fixture.Intern("Damage")) == 2);
    CHECK(!system.SenseNameOf(1).IsNone());
    CHECK(system.SenseInstance(1) == nullptr);
    CHECK(system.InstantiatedSense<AiSenseHearing>() == nullptr);

    auto again = system.RegisterSenseType(
        AiSenseTypeInfo::Of<AiSenseTeam, AiSenseConfigTeam>(AiSenseHearing::SenseTypeName));
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    for (const char* name : ExtraSenseNames) {
        CHECK(system.RegisterSenseType(
            AiSenseTypeInfo::Of<AiSenseTeam, AiSenseConfigTeam>(StringView(name))));
    }

    CHECK(system.SenseTypeCount() == MaxAiSenses);
    auto full = system.RegisterSenseType(
        AiSenseTypeInfo::Of<AiSenseTeam, AiSenseConfigTeam>(StringView("Overflow")));
    CHECK(full.Error() == ErrorCode::CapacityExceeded);

    auto made = system.InstantiateSense(1);
    REQUIRE(made);
    CHECK(made.Value() == system.SenseInstance(1));
    CHECK(system.InstantiatedSense<AiSenseHearing>() == made.Value());

    // 두 번째 시스템은 World 자리를 얻지 못한다.
    SystemAllocator allocator;
    AiPerceptionSystem second(allocator);
    CHECK(second.Initialize(fixture.Current()).Error() == ErrorCode::AlreadyRegistered);
    second.Deinitialize(fixture.Current());
    CHECK(fixture.Current().CurrentNoiseHandler() != nullptr);
    CHECK(fixture.Current().CurrentActorPlayObserver() != nullptr);
}

// 9.11절: 깨어나기 전 설정은 OnAwake가 등록하고, 뒤에 더한 설정은 바로 등록한다. allow list, 감각
// 없는 설정, AiController 연결, 파괴 때 listener 해제.
TEST(AiPerceptionComponent_ListenerLifecycle) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    AiPerceptionSystem& system = fixture.System();
    const Listener listener =
        fixture.ListenerAt(Vec3d(), HomeTeam, [](AiPerceptionComponent& perception) noexcept {
            ConfigureHearing(perception);
            CHECK(perception.ConfigureSense(AiSenseConfigDamage()));
            // 감각 종류가 없는 기반 설정은 건너뛴다(Warning).
            CHECK(perception.sensesConfig.TryPushBack(InstancedStruct<AiSenseConfig>()));
        });
    REQUIRE(!listener.perception.IsNull());
    CHECK(system.ListenerCount() == 1);
    const AiSenseId hearing = system.SenseIdOf(AiSenseHearing::SenseTypeName);
    const AiSenseId damage = system.SenseIdOf(AiSenseDamage::SenseTypeName);
    const AiSenseId touch = system.SenseIdOf(AiSenseTouch::SenseTypeName);
    CHECK(system.SenseInstance(hearing) != nullptr);
    CHECK(system.SenseInstance(touch) == nullptr);

    auto linked = world.With<AiController>(listener.controller, [](AiController& value) noexcept {
        return value.PerceptionComponent();
    });
    REQUIRE(linked);
    CHECK(linked.Value() == listener.perception);

    auto state =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            CHECK(value.ListenerId() != InvalidAiPerceptionListenerId);
            CHECK(value.PerceptionFilter().ShouldRespondTo(hearing));
            CHECK(value.PerceptionFilter().ShouldRespondTo(damage));
            CHECK(value.IsSenseEnabled(hearing));
            CHECK(value.TeamIdentifier() == GenericTeamId::FromId(HomeTeam));
            CHECK(value.BodyActor() == listener.pawn);
            value.UpdatePerceptionAllowList(hearing, false);
            CHECK(!value.IsSenseEnabled(hearing));
            // 설정 없는 감각은 무시한다(Warning).
            value.UpdatePerceptionAllowList(touch, true);
            CHECK(!value.PerceptionFilter().ShouldRespondTo(touch));
            // 깨어난 뒤 더한 설정은 바로 등록된다.
            CHECK(value.ConfigureSense(AiSenseConfigTouch()));
            CHECK(value.IsSenseEnabled(touch));
            return value.ListenerId();
        });
    REQUIRE(state);
    const AiPerceptionListener* record = system.FindListener(state.Value());
    REQUIRE(record != nullptr);
    CHECK(!record->HasSense(hearing));
    CHECK(record->HasSense(damage));
    CHECK(record->HasSense(touch));
    CHECK(system.SenseInstance(touch) != nullptr);

    REQUIRE(world.DestroyComponent(listener.perception));
    fixture.Frames(1);
    CHECK(system.ListenerCount() == 0);
}

// 9.13절 hearing: MakeNoise는 다음 Tick에 닿는다, 범위·loudness·maxRange, 소속(아군 소음은 적만
// 듣는 감각에 닿지 않는다), maxAge 만료.
TEST(AiSenseHearing_MakeNoise) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Listener listener =
        fixture.ListenerAt(Vec3d(), HomeTeam, [](AiPerceptionComponent& perception) noexcept {
            ConfigureHearing(perception, ShortMaxAge);
        });
    REQUIRE(!listener.perception.IsNull());
    const ObjectHandle near = fixture.PawnAt(Vec3d(500.0, 0.0, 0.0));
    const ObjectHandle far = fixture.PawnAt(Vec3d(1000.0, 0.0, 0.0));
    const ObjectHandle capped = fixture.PawnAt(Vec3d(0.0, 500.0, 0.0));
    REQUIRE(!near.IsNull());
    REQUIRE(!far.IsNull());
    REQUIRE(!capped.IsNull());
    fixture.Frames(1);

    REQUIRE(world.With<Actor>(near, [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    REQUIRE(world.With<Actor>(far, [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    REQUIRE(world.With<Actor>(capped, [](Actor& actor) noexcept {
        return actor.MakeNoise(1.0f, ObjectHandle(), {}, 300.0f);
    }));
    fixture.Frames(1);
    // 지연 0 자극도 다음 Tick에 배달된다(UE DeliverDelayedStimuli의 < 비교).
    CHECK(!fixture.Knows(listener.perception, near));
    fixture.Frames(1);
    CHECK(fixture.SenseActive(listener.perception, near, AiSenseHearing::SenseTypeName));
    CHECK(!fixture.Knows(listener.perception, far));
    CHECK(!fixture.Knows(listener.perception, capped));

    // loudness 2면 범위가 768 × 2다.
    REQUIRE(world.With<Actor>(far, [](Actor& actor) noexcept { return actor.MakeNoise(2.0f); }));
    fixture.Frames(2);
    CHECK(fixture.SenseActive(listener.perception, far, AiSenseHearing::SenseTypeName));

    // 같은 team(아군)이 낸 소음은 적만 듣는 hearing에 닿지 않는다.
    const ObjectHandle friendly = fixture.TeamAi(HomeTeam);
    AiSenseHearing::ReportNoiseEvent(world, Vec3d(100.0, 0.0, 0.0), 1.0f, friendly);
    fixture.Frames(2);
    CHECK(!fixture.Knows(listener.perception, friendly));

    // maxAge가 지나면 만료된다(정보는 남는다 — forgetStaleActors 거짓).
    fixture.Frames(ExpireFrames);
    auto expired =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* info = value.ActorInfo(near);
            const AiSenseId hearing = fixture.System().SenseIdOf(AiSenseHearing::SenseTypeName);
            return info != nullptr && !info->HasKnownStimulusOfSense(hearing) &&
                   !info->HasAnyCurrentStimulus();
        });
    REQUIRE(expired);
    CHECK(expired.Value());
}

// 9.13절 damage·touch·team·prediction: 받는 쪽 찾기(Pawn → Controller), 적 태도, team 범위, 예측
// 위치.
TEST(AiSenseEvents_DamageTouchTeamPrediction) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Listener listener =
        fixture.ListenerAt(Vec3d(), HomeTeam, [](AiPerceptionComponent& perception) noexcept {
            CHECK(perception.ConfigureSense(AiSenseConfigDamage()));
            CHECK(perception.ConfigureSense(AiSenseConfigTouch()));
            CHECK(perception.ConfigureSense(AiSenseConfigTeam()));
            CHECK(perception.ConfigureSense(AiSenseConfigPrediction()));
        });
    REQUIRE(!listener.perception.IsNull());
    const Listener enemyListener = fixture.ListenerAt(
        Vec3d(300.0, 0.0, 0.0), EnemyTeam, [](AiPerceptionComponent& perception) noexcept {
            CHECK(perception.ConfigureSense(AiSenseConfigTeam()));
        });
    REQUIRE(!enemyListener.perception.IsNull());
    const ObjectHandle attacker = fixture.TeamAi(EnemyTeam);
    const ObjectHandle bystander = fixture.PawnAt(Vec3d(0.0, 2000.0, 0.0));
    REQUIRE(!attacker.IsNull());
    REQUIRE(!bystander.IsNull());
    fixture.Frames(1);

    // damage: 맞은 Pawn의 Controller가 받는다. 원천은 instigator(적 team AI)이고 적이다.
    AiSenseDamage::ReportDamageEvent(world, listener.pawn, attacker, DamageAmount,
                                     Vec3d(50.0, 0.0, 0.0), AiInvalidLocation);
    // perception이 없는 Actor가 맞으면 아무도 받지 않는다.
    AiSenseDamage::ReportDamageEvent(world, bystander, attacker, DamageAmount, AiInvalidLocation,
                                     AiInvalidLocation);
    fixture.Frames(1);
    CHECK(fixture.SenseActive(listener.perception, attacker, AiSenseDamage::SenseTypeName));
    auto damaged =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* info = value.ActorInfo(attacker);
            const AiSenseId damage = fixture.System().SenseIdOf(AiSenseDamage::SenseTypeName);
            CHECK(info != nullptr && info->isHostile);
            CHECK(info != nullptr && Near(info->lastSensedStimuli[damage].strength, DamageAmount));
            // hit 위치가 무효면 감지 위치로 채운다.
            CHECK(info != nullptr && Near(info->ReceiverLocation(damage).x, 50.0));
            Array<ObjectHandle> hostile(fixture.allocator);
            CHECK(value.HostileActors(hostile));
            return hostile.Size() == 1 && hostile[0] == attacker;
        });
    REQUIRE(damaged);
    CHECK(damaged.Value());

    // touch: 닿게 한 쪽이 원천이다.
    AiSenseTouch::ReportTouchEvent(world, listener.pawn, bystander, Vec3d(1.0, 2.0, 3.0));
    fixture.Frames(1);
    CHECK(fixture.SenseActive(listener.perception, bystander, AiSenseTouch::SenseTypeName));

    // team: 같은 team이고 broadcaster(원점의 AI) 범위 안인 listener만 받는다.
    const ObjectHandle broadcaster = fixture.TeamAi(HomeTeam);
    constexpr float InformationAge = 2.0f;
    AiSenseTeam::ReportTeamEvent(world, AiTeamStimulusEvent::Make(world, broadcaster, attacker,
                                                                  Vec3d(900.0, 0.0, 0.0), 1000.0f,
                                                                  InformationAge));
    fixture.Frames(1);
    auto told =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* info = value.ActorInfo(attacker);
            const AiSenseId team = fixture.System().SenseIdOf(AiSenseTeam::SenseTypeName);
            return info != nullptr && info->IsSenseActive(team) &&
                   Near(info->StimulusLocation(team).x, 900.0) &&
                   info->lastSensedStimuli[team].Age() >= InformationAge;
        });
    REQUIRE(told);
    CHECK(told.Value());
    CHECK(!fixture.Knows(enemyListener.perception, attacker));

    // prediction: 지금 위치 + 속도 × 시간.
    const ObjectHandle runner = fixture.PawnAt(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!runner.IsNull());
    (void)world.With<Actor>(runner, [&](Actor& actor) noexcept {
        (void)world.With<SceneComponent>(actor.RootComponent(), [](SceneComponent& scene) noexcept {
            scene.SetComponentVelocity(Vec3d(100.0, 0.0, 0.0));
        });
    });
    AiSensePrediction::RequestPawnPredictionEvent(world, listener.pawn, runner, 0.5f);
    fixture.Frames(1);
    auto predicted =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* info = value.ActorInfo(runner);
            const AiSenseId prediction =
                fixture.System().SenseIdOf(AiSensePrediction::SenseTypeName);
            return info != nullptr && Near(info->StimulusLocation(prediction).x, 150.0);
        });
    REQUIRE(predicted);
    CHECK(predicted.Value());
}

// 9.12절: 자동 등록, 모르는 이름 건너뜀, 감각 하나 해제, Actor 끝에 풀림.
TEST(AiPerceptionStimuliSource_Register) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    AiPerceptionSystem& system = fixture.System();
    const Name hearingName = fixture.Intern(AiSenseHearing::SenseTypeName);
    const Name touchName = fixture.Intern(AiSenseTouch::SenseTypeName);
    const Name unknownName = fixture.Intern("NoSuchSense");
    const AiSenseId hearing = system.SenseIdOf(hearingName);
    const AiSenseId touch = system.SenseIdOf(touchName);

    auto actor = world.SpawnActorDeferred<Pawn>();
    REQUIRE(actor);
    auto source = world.AddComponent<AiPerceptionStimuliSourceComponent>(actor.Value());
    REQUIRE(source);
    (void)world.With<AiPerceptionStimuliSourceComponent>(
        source.Value(), [&](AiPerceptionStimuliSourceComponent& value) noexcept {
            value.autoRegisterAsSource = true;
            CHECK(value.registerAsSourceForSenses.TryPushBack(hearingName));
            CHECK(value.registerAsSourceForSenses.TryPushBack(Name()));
            CHECK(value.registerAsSourceForSenses.TryPushBack(unknownName));
        });
    REQUIRE(world.FinishSpawning(actor.Value()));
    fixture.Frames(1);
    CHECK(system.SourceSenses(actor.Value()).ShouldRespondTo(hearing));
    CHECK(!system.SourceSenses(actor.Value()).ShouldRespondTo(touch));

    auto changed = world.With<AiPerceptionStimuliSourceComponent>(
        source.Value(), [&](AiPerceptionStimuliSourceComponent& value) noexcept {
            CHECK(value.IsRegistered());
            CHECK(value.registerAsSourceForSenses.Size() == 2); // None은 지웠다
            CHECK(value.RegisterForSense(touchName));
            CHECK(value.RegisterForSense(unknownName).Error() == ErrorCode::NotFound);
            return Result<void>::Success();
        });
    REQUIRE(changed);
    fixture.Frames(1);
    CHECK(system.SourceSenses(actor.Value()).ShouldRespondTo(touch));

    (void)world.With<AiPerceptionStimuliSourceComponent>(
        source.Value(), [&](AiPerceptionStimuliSourceComponent& value) noexcept {
            value.UnregisterFromSense(hearingName);
        });
    CHECK(!system.SourceSenses(actor.Value()).ShouldRespondTo(hearing));
    CHECK(system.SourceSenses(actor.Value()).ShouldRespondTo(touch));

    // Actor가 끝나면 원천에서 빠진다.
    REQUIRE(world.DestroyActor(actor.Value()));
    fixture.Frames(1);
    CHECK(system.SourceSenses(actor.Value()).IsEmpty());
}

// 9.11절: 통지 넷의 순서·조건, AiController ActorsPerceptionUpdated, 잊기, 관찰자 해제, 죽은 대상.
TEST(AiPerceptionComponent_ObserversAndForget) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Listener listener =
        fixture.ListenerAt(Vec3d(), HomeTeam, [](AiPerceptionComponent& perception) noexcept {
            CHECK(perception.ConfigureSense(AiSenseConfigDamage()));
        });
    REQUIRE(!listener.perception.IsNull());
    const ObjectHandle attacker = fixture.TeamAi(EnemyTeam);
    const ObjectHandle second = fixture.TeamAi(EnemyTeam);
    NoticeRecord record;
    const int owner = 0;
    auto added =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            return value.AddObserver(&owner,
                                     AiPerceptionObserver::CreateLambda(
                                         [&record](const AiPerceptionComponent& component,
                                                   const AiPerceptionNotice& notice) noexcept {
                                             record.OnNotice(component, notice);
                                         }));
        });
    REQUIRE(added);
    REQUIRE(added.Value());
    fixture.Frames(1);

    AiSenseDamage::ReportDamageEvent(world, listener.pawn, attacker, DamageAmount, Vec3d(),
                                     Vec3d());
    AiSenseDamage::ReportDamageEvent(world, listener.pawn, second, DamageAmount, Vec3d(), Vec3d());
    fixture.Frames(1);
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionUpdated) == 2);
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionInfoUpdated) == 2);
    CHECK(record.CountOf(AiPerceptionNoticeKind::PerceptionUpdated) == 1);
    CHECK(record.lastUpdatedCount == 2);
    CHECK(record.kinds[0] == AiPerceptionNoticeKind::TargetPerceptionUpdated);
    CHECK(record.kinds[1] == AiPerceptionNoticeKind::TargetPerceptionInfoUpdated);
    CHECK(record.kinds[record.count - 1] == AiPerceptionNoticeKind::PerceptionUpdated);
    auto updates = world.With<PerceivingAi>(listener.controller, [](PerceivingAi& value) noexcept {
        return value.updates == 1 && value.lastCount == 2;
    });
    REQUIRE(updates);
    CHECK(updates.Value());

    // 잊기: Forgotten 통지 하나, 정보가 빠진다.
    (void)fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
        value.ForgetActor(attacker);
        CHECK(value.ActorInfo(attacker) == nullptr);
        CHECK(value.PerceivedActorCount() == 1);
    });
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionForgotten) == 1);

    // 죽은 대상은 질의에서 빠지고 다음 처리에서 지운다.
    REQUIRE(world.DestroyActor(second));
    fixture.Frames(1);
    auto dead =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            Array<ObjectHandle> known(fixture.allocator);
            CHECK(value.KnownPerceivedActors(Name(), known));
            return known.IsEmpty();
        });
    REQUIRE(dead);
    CHECK(dead.Value());

    // 관찰자를 풀면 더 오지 않는다.
    const usize before = record.count;
    (void)fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
        value.RemoveObserversFrom(&owner);
    });
    AiSenseDamage::ReportDamageEvent(world, listener.pawn, attacker, DamageAmount, Vec3d(),
                                     Vec3d());
    fixture.Frames(1);
    CHECK(record.count == before);
    CHECK(fixture.SenseActive(listener.perception, attacker, AiSenseDamage::SenseTypeName));
    // 죽은 대상의 정보는 지워졌다(질의 거르기만이 아니다).
    auto removed =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            return value.ActorInfo(second) == nullptr && value.PerceivedActorCount() == 1;
        });
    REQUIRE(removed);
    CHECK(removed.Value());
}

// 9.11절 aging: maxAge가 지나면 AgeStimuli가 만료 자극을 다시 넣고 ProcessStimuli가 처리한다 —
// 바뀔 때만 알리는 감각이 아니면 만료 frame에 TargetPerceptionUpdated·ActorsPerceptionUpdated가
// 온다. forgetStaleActors가 거짓이면 정보는 남는다.
TEST(AiPerceptionComponent_AgingNotifiesExpiry) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Listener listener =
        fixture.ListenerAt(Vec3d(), HomeTeam, [](AiPerceptionComponent& perception) noexcept {
            ConfigureHearing(perception, ShortMaxAge);
        });
    REQUIRE(!listener.perception.IsNull());
    const ObjectHandle noisy = fixture.PawnAt(Vec3d(300.0, 0.0, 0.0));
    REQUIRE(!noisy.IsNull());
    NoticeRecord record;
    const int owner = 0;
    auto added =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            return value.AddObserver(&owner,
                                     AiPerceptionObserver::CreateLambda(
                                         [&record](const AiPerceptionComponent& component,
                                                   const AiPerceptionNotice& notice) noexcept {
                                             record.OnNotice(component, notice);
                                         }));
        });
    REQUIRE(added && added.Value());
    fixture.Frames(1);

    REQUIRE(world.With<Actor>(noisy, [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    fixture.Frames(2);
    REQUIRE(fixture.SenseActive(listener.perception, noisy, AiSenseHearing::SenseTypeName));
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionUpdated) == 1);
    auto heard = world.With<PerceivingAi>(
        listener.controller, [](PerceivingAi& value) noexcept { return value.updates; });
    REQUIRE(heard);
    CHECK(heard.Value() == 1);

    fixture.Frames(ExpireFrames);
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionUpdated) == 2);
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionForgotten) == 0);
    auto expired = world.With<PerceivingAi>(
        listener.controller, [](PerceivingAi& value) noexcept { return value.updates; });
    REQUIRE(expired);
    CHECK(expired.Value() == 2);
    CHECK(fixture.Knows(listener.perception, noisy));
    CHECK(!fixture.SenseActive(listener.perception, noisy, AiSenseHearing::SenseTypeName));
}

// 9.11절 forgetStaleActors(AI 설정 Engine/Ai): 만료로 현재 자극이 없어진 대상은 잊는다
// (TargetPerceptionForgotten 한 번, 정보 없음).
TEST(AiPerceptionComponent_ForgetStaleActors) {
    test::config::ConfigFixture settings;
    REQUIRE(GeneratedType<CollisionChannel>::Register(settings.types));
    REQUIRE(GeneratedType<AiSettings>::Register(settings.types));
    config::ConfigContext& context = settings.Context();
    REQUIRE(context.RegisterSettings<AiSettings>());
    REQUIRE(context.AddLayerText(config::ConfigLayer::Project, "test", "Engine", "<test>",
                                 R"({ "Ai": { "forgetStaleActors": true } })"));
    REQUIRE(context.Sync());
    REQUIRE(context.Get<AiSettings>().forgetStaleActors);

    PerceptionFixture fixture;
    fixture.config.settings = &context;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Listener listener =
        fixture.ListenerAt(Vec3d(), HomeTeam, [](AiPerceptionComponent& perception) noexcept {
            ConfigureHearing(perception, ShortMaxAge);
        });
    REQUIRE(!listener.perception.IsNull());
    const ObjectHandle noisy = fixture.PawnAt(Vec3d(300.0, 0.0, 0.0));
    REQUIRE(!noisy.IsNull());
    NoticeRecord record;
    const int owner = 0;
    auto added =
        fixture.WithPerception(listener.perception, [&](AiPerceptionComponent& value) noexcept {
            return value.AddObserver(&owner,
                                     AiPerceptionObserver::CreateLambda(
                                         [&record](const AiPerceptionComponent& component,
                                                   const AiPerceptionNotice& notice) noexcept {
                                             record.OnNotice(component, notice);
                                         }));
        });
    REQUIRE(added && added.Value());
    fixture.Frames(1);

    REQUIRE(world.With<Actor>(noisy, [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    fixture.Frames(2);
    REQUIRE(fixture.Knows(listener.perception, noisy));
    fixture.Frames(ExpireFrames);
    CHECK(!fixture.Knows(listener.perception, noisy));
    CHECK(record.CountOf(AiPerceptionNoticeKind::TargetPerceptionForgotten) == 1);
    // 엔진보다 설정 문맥이 오래 살아야 한다(fixture가 먼저 끝난다).
}

} // namespace rocks::ai_perception_tests_file
