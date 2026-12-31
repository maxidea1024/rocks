#include <Ai/Tests/BehaviorTreeRunSupport.h>
#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/AiSystemSwitch.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.generated.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseHearing.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Base/InitializerList.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// WorldSettings::enableAiSystem 시험이다(Docs/Design/WorldSettings 3.5절 WT6): AI를 끈 World에서는
// behavior tree·blackboard·perception·환경 질의가 시작되지 않고, 켠 World에서는 같은 순서가 모두
// 된다.
namespace rocks::eqs_test::ai_switch_file {

namespace {

const Vec3d QueryPoints[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0)};

const char* const TreeRefused =
    "Behavior tree ({Asset}) is not run: the AI system is disabled in World Settings";
const char* const BlackboardRefused =
    "Blackboard {Asset} is not initialized: the AI system is disabled in World Settings";
const char* const QueriesRefused =
    "Environment queries are not run: the AI system is disabled in World Settings";

// 엔진에 World를 하나 더 만들고, 플레이 전에 AI 스위치를 정한다.
World* MakeWorld(EqsWorld& host, bool enableAi) noexcept {
    const WorldSubsystemType subsystems[] = {AiSystem::Type(), EnvQueryManager::Type(),
                                             AiPerceptionSystem::Type()};
    WorldCreateDesc desc;
    desc.name = enableAi ? "WithAi" : "WithoutAi";
    desc.timeStep = {FrameSeconds, 0.25, 8};
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    desc.beginPlay = false;
    auto created = host.engine->CreateWorld(desc);
    if (!created) {
        return nullptr;
    }

    World& world = *created.Value();
    auto written = world.WithWorldSettings<WorldSettings>(
        [enableAi](WorldSettings& settings) noexcept { settings.enableAiSystem = enableAi; });
    return written ? &world : nullptr;
}

// 만든 World를 바로 시작한다. 쓴 스위치는 BeginPlay가 읽는다.
World* StartWorld(EqsWorld& host, bool enableAi) noexcept {
    World* const world = MakeWorld(host, enableAi);
    return world != nullptr && world->BeginPlay() ? world : nullptr;
}

// AI를 끈 WorldSettings가 있는 레벨을 author에서 지어 world에 주 Level로 편입한다.
Result<void> AdoptMapWithoutAi(EqsWorld& host, World& author, World& world) noexcept {
    auto level = author.CreateLevel("WithoutAi");
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    SpawnParams params;
    params.level = level.Value();
    auto settings = author.SpawnActor<WorldSettings>(params);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto written = author.With<WorldSettings>(
        settings.Value(), [](WorldSettings& value) noexcept { value.enableAiSystem = false; });
    if (!written) {
        return written;
    }

    auto bytes = SaveObjectGraph(host.allocator, author.Objects(), author.Access(), level.Value());
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Result<void>::Failure(permit.Error());
    }

    ObjectGraphLoadOptions options;
    options.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(host.allocator, world.Objects(), world.Objects().Types(),
                                  world.Access(), bytes.Value().View(), options);
    if (!loaded) {
        return Result<void>::Failure(loaded.Error());
    }

    LevelAdoptOptions adopt;
    adopt.main = true;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(adopt));
    return adopted ? Result<void>::Success() : Result<void>::Failure(adopted.Error());
}

} // namespace

TEST(AiSystemSwitch_GatesNewWork) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    EqsScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, "Count", BlackboardKeyKind::Int));
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.SetBoard(tree, board));
    REQUIRE(scene.AddChild(root, test::ai_bt_run::MakeTask(scene, tree, "Work")));
    auto built = scene.Build(tree);
    REQUIRE(built);
    const SharedPtr<const BlackboardLayout> layout = built.Value()->Template(0)->Blackboard();
    REQUIRE(static_cast<bool>(layout));

    const ObjectHandle query = scene.Query(1);
    REQUIRE(!scene.AddOption(query, scene.Points(query, Span<const Vec3d>(QueryPoints))).IsNull());
    auto queryTemplate = scene.BuildQuery(query);
    REQUIRE(queryTemplate);

    EqsWorld host;
    REQUIRE(host.Start());
    for (const bool enableAi : {false, true}) {
        scene.events.Clear();
        (void)logs.logs.Pump();
        logs.capture.count = 0;
        World* const started = StartWorld(host, enableAi);
        REQUIRE(started != nullptr);
        World& world = *started;
        CHECK(IsAiSystemEnabled(world) == enableAi);
        // Subsystem 자체는 늘 있다(이미 건 것을 풀 수 있어야 한다).
        auto* const perception = world.GetSubsystem<AiPerceptionSystem>();
        REQUIRE(perception != nullptr);
        CHECK(FindActiveAiSubsystem<AiPerceptionSystem>(world) ==
              (enableAi ? perception : nullptr));

        // blackboard와 behavior tree.
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto blackboard = world.AddComponent<BlackboardComponent>(actor.Value());
        auto brain = world.AddComponent<BehaviorTreeComponent>(actor.Value());
        REQUIRE(blackboard && brain);
        auto initialized = world.With<BlackboardComponent>(
            blackboard.Value(), [&](BlackboardComponent& value) noexcept {
                return value.InitializeBlackboard(layout);
            });
        CHECK(initialized.IsOk() == enableAi);
        CHECK(enableAi || initialized.Error() == ErrorCode::NotReady);
        auto run = world.With<BehaviorTreeComponent>(
            brain.Value(), [&](BehaviorTreeComponent& value) noexcept {
                return value.StartTree(built.Value(), BtExecutionMode::Looped);
            });
        CHECK(run.IsOk() == enableAi);
        auto running = world.With<BehaviorTreeComponent>(
            brain.Value(),
            [](BehaviorTreeComponent& value) noexcept { return value.TreeHasBeenStarted(); });
        CHECK(running && running.Value() == enableAi);

        // perception: listener와 원천.
        auto listener = world.SpawnActorDeferred<Actor>();
        REQUIRE(listener);
        auto senses = world.AddComponent<AiPerceptionComponent>(listener.Value());
        auto source = world.AddComponent<AiPerceptionStimuliSourceComponent>(listener.Value());
        REQUIRE(senses && source);
        CHECK(world.With<AiPerceptionComponent>(
            senses.Value(), [](AiPerceptionComponent& value) noexcept {
                return value.ConfigureSense(AiSenseConfigHearing());
            }));
        REQUIRE(world.FinishSpawning(listener.Value()));
        CHECK(perception->ListenerCount() == (enableAi ? 1u : 0u));
        const Name sight =
            perception->SenseNameOf(perception->SenseIdOf(AiSenseSight::SenseTypeName));
        auto registered = world.With<AiPerceptionStimuliSourceComponent>(
            source.Value(), [sight](AiPerceptionStimuliSourceComponent& value) noexcept {
                return value.RegisterForSense(sight);
            });
        CHECK(registered.IsOk() == enableAi);
        CHECK(enableAi || registered.Error() == ErrorCode::NotReady);

        // 환경 질의.
        const EnvQueryRequest request(host.allocator, queryTemplate.Value(), actor.Value());
        const int32 id =
            request.Execute(world, EnvQueryRunMode::SingleResult, EnvQueryFinishedDelegate());
        CHECK((id != EnvQueryInvalidId) == enableAi);
        // manager를 직접 불러도 같다.
        auto* const queries = world.GetSubsystem<EnvQueryManager>();
        REQUIRE(queries != nullptr);
        CHECK(static_cast<bool>(queries->RunInstantQuery(request, EnvQueryRunMode::SingleResult)) ==
              enableAi);
        CHECK(perception->RegisterSource(sight, actor.Value()).IsOk() == enableAi);

        // 거부는 Info다. 질의는 되풀이해도 World마다 한 번만 알린다.
        const uint32 refused = enableAi ? 0u : 1u;
        CHECK(logs.Count(LogLevel::Info, TreeRefused) == refused);
        CHECK(logs.Count(LogLevel::Info, BlackboardRefused) == refused);
        CHECK(logs.Count(LogLevel::Info, QueriesRefused) == refused);
        CHECK(logs.Count(LogLevel::Warning, "Missing EQS manager!") == 0);

        CHECK(host.engine->RunFrame());
        CHECK(host.engine->RunFrame());
        CHECK((scene.events.CountOf("Work", ai_fixture::TestEventKind::Execute) > 0) == enableAi);

        REQUIRE(world.DestroyActor(listener.Value()));
        CHECK(host.engine->RunFrame());
        CHECK(perception->ListenerCount() == 0);
    }
}

// AI를 켜고 플레이하던 World에 AI를 끈 맵이 주 Level로 들어온다. 새 일은 거부하고, 이미 건
// listener는 감각을 끄거나 풀 수 있다.
TEST(AiSystemSwitch_MapTurnsAiOffWhilePlaying) {
    EqsScene scene;
    REQUIRE(scene.registered);
    EqsWorld host;
    REQUIRE(host.Start());
    World* const author = MakeWorld(host, true);
    World* const started = StartWorld(host, true);
    REQUIRE(author != nullptr && started != nullptr);
    World& world = *started;
    auto* const perception = world.GetSubsystem<AiPerceptionSystem>();
    REQUIRE(perception != nullptr);

    auto listener = world.SpawnActorDeferred<Actor>();
    REQUIRE(listener);
    auto senses = world.AddComponent<AiPerceptionComponent>(listener.Value());
    REQUIRE(senses);
    // team이 없는 Actor끼리는 아군이고, 기본 설정은 적만 듣는다.
    AiSenseConfigHearing hearsFriends;
    hearsFriends.detectionByAffiliation.detectFriendlies = true;
    const auto configured = world.With<AiPerceptionComponent>(
        senses.Value(), [&hearsFriends](AiPerceptionComponent& value) noexcept {
            return value.ConfigureSense(hearsFriends).IsOk();
        });
    REQUIRE(configured && configured.Value());
    REQUIRE(world.FinishSpawning(listener.Value()));
    REQUIRE(perception->ListenerCount() == 1);
    const Name hearing =
        perception->SenseNameOf(perception->SenseIdOf(AiSenseHearing::SenseTypeName));
    const auto hears = [&]() noexcept {
        auto enabled = world.With<AiPerceptionComponent>(
            senses.Value(), [hearing](AiPerceptionComponent& value) noexcept {
                return value.IsSenseEnabled(hearing);
            });
        return enabled && enabled.Value();
    };
    const auto knownActors = [&]() noexcept {
        Array<ObjectHandle> known(host.allocator);
        auto read = world.With<AiPerceptionComponent>(
            senses.Value(), [&](AiPerceptionComponent& value) noexcept {
                return value.KnownPerceivedActors(hearing, known);
            });
        CHECK(read);
        return known.Size();
    };
    CHECK(hears());
    const auto makeNoise = [&]() noexcept {
        auto noisy = world.SpawnActor<Actor>();
        CHECK(noisy);
        if (!noisy) {
            return ObjectHandle();
        }

        // instigator가 없는 소음은 버려지므로 자기를 준다.
        const auto made = world.With<Actor>(noisy.Value(), [](Actor& actor) noexcept {
            return actor.MakeNoise(1.0f, actor.Handle()).IsOk();
        });
        CHECK(made && made.Value());
        for (int32 frame = 0; frame < 3; ++frame) {
            CHECK(host.engine->RunFrame());
        }

        return noisy.Value();
    };
    // 맵이 들어오기 전에는 소음이 들린다.
    CHECK(!makeNoise().IsNull());
    CHECK(knownActors() == 1);

    REQUIRE(AdoptMapWithoutAi(host, *author, world));
    REQUIRE(!IsAiSystemEnabled(world));
    CHECK(FindActiveAiSubsystem<AiPerceptionSystem>(world) == nullptr);
    CHECK(perception->ListenerCount() == 1);

    // 새 원천과 소음은 받지 않는다.
    const ObjectHandle late = makeNoise();
    CHECK(knownActors() == 1);
    auto source = perception->RegisterSource(hearing, late);
    CHECK(!source && source.Error() == ErrorCode::NotReady);

    // 이미 건 listener는 감각을 끌 수 있고, 지우면 빠진다.
    CHECK(hears());
    CHECK(world.With<AiPerceptionComponent>(senses.Value(),
                                            [hearing](AiPerceptionComponent& value) noexcept {
                                                value.SetSenseEnabled(hearing, false);
                                            }));
    CHECK(!hears());
    REQUIRE(world.DestroyActor(listener.Value()));
    CHECK(host.engine->RunFrame());
    CHECK(perception->ListenerCount() == 0);
}

} // namespace rocks::eqs_test::ai_switch_file
