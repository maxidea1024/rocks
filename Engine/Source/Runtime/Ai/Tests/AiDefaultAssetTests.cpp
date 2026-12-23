#include <Ai/Tests/AiCookedSceneSupport.h>
#include <Ai/Tests/BehaviorTreeTestSupport.h>

#include <EngineAudio/Tests/AudioEngineTestSupport.h>
#include <EngineAudio/Tests/CookedClipTestSupport.h>

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlaySound.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlaySound.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <AiTestFixtures/TestTask.generated.h>
#include <AiTestFixtures/TestTask.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundSource.generated.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/SoftObjectRef.h>

// AI 기본 에셋 로드 시험이다(Docs/Design/AiRuntime 6.6절·6.7절·6.9절, CR31 AI2d2): 기본 behavior
// tree 에셋(대기 중 시작 안 함, 대기 중 StartLogic, 묶음 공유, 로드 실패)과 Possess·늦은 기본
// blackboard의 SelfActor. 쿠킹 장면(AssetManager)은 엔진보다 먼저 만들어 나중에 없앤다.
namespace rocks::test {

namespace ai_default_asset_tests_file {

namespace {

constexpr uint64 ManagerContextHigh = 0x414944454641ull; // "AIDEFA"
// 트리·blackboard 패키지 번호다(TreeIdBase·BoardIdBase 위 — 매니페스트는 id 오름차순).
constexpr uint64 GuardTree = 1;
constexpr uint64 GuardBoard = 1;
// 매니페스트에 없는 트리 번호다.
constexpr uint64 MissingTree = 0x3f;

// 트리가 재생하는 쿠킹 사운드의 패키지 번호·길이(frame)·크기다.
constexpr uint64 SoundAsset = 0x6300;
constexpr uint32 SoundFrames = 4800;
constexpr float SoundLevel = 0.25f;

constexpr const char* WaitsTemplate = "Behavior tree start waits for the default tree asset";
constexpr const char* SkippingTemplate = "StartLogic: Skipping, logic already started.";
constexpr const char* NotFoundTemplate = "StartLogic: Could not find BehaviorTree asset to run.";
constexpr const char* LoadFailedTemplate = "Behavior tree {Asset} failed to load: {Error}";
constexpr const char* RequestFailedTemplate =
    "Behavior tree {Asset} could not be requested: {Error}";
constexpr const char* CantUseSoundTemplate =
    "Behavior tree ({Tree}) task ({Node}) can't use sound ({Sound}): {Error}";

// 지연 Spawn한 actorType Actor에 T를 붙이고 setup(component)을 부른 뒤 FinishSpawning한다.
template <class ActorType, class T, class Setup>
bool SpawnWith(World& world, ObjectHandle& actor, ObjectHandle& component, Setup&& setup) noexcept {
    auto spawned = world.SpawnActorDeferred<ActorType>();
    if (!spawned) {
        return false;
    }

    actor = spawned.Value();
    auto added = world.AddComponent<T>(actor);
    if (!added) {
        return false;
    }

    component = added.Value();
    auto set = world.With<T>(component, [&](T& value) noexcept { return setup(value); });
    return set && set.Value() && world.FinishSpawning(actor).IsOk();
}

// Actor에 기본 트리(asset id)를 가진 BehaviorTreeComponent를 붙인다.
bool SpawnBrain(ai_cooked::AiAssetWorld& world, uint64 id, ObjectHandle& actor,
                ObjectHandle& brain) noexcept {
    SoftObjectRef<BehaviorTree> asset(world.allocator);
    if (!asset.TryAssign(asset_test::FixedId(id), StringView())) {
        return false;
    }

    return SpawnWith<Actor, BehaviorTreeComponent>(
        world.Current(), actor, brain, [&](BehaviorTreeComponent& value) noexcept {
            return value.SetDefaultBehaviorTreeAsset(asset).IsOk();
        });
}

template <class Function>
auto OnBrain(ai_cooked::AiAssetWorld& world, ObjectHandle brain, Function&& function) noexcept {
    return world.Current().With<BehaviorTreeComponent>(brain, Forward<Function>(function));
}

void StartLogic(ai_cooked::AiAssetWorld& world, ObjectHandle brain) noexcept {
    CHECK(OnBrain(world, brain, [](BehaviorTreeComponent& value) noexcept { value.StartLogic(); }));
}

bool Started(ai_cooked::AiAssetWorld& world, ObjectHandle brain) noexcept {
    auto started = OnBrain(world, brain, [](BehaviorTreeComponent& value) noexcept {
        return value.TreeHasBeenStarted();
    });
    return started && started.Value();
}

const BehaviorTreeTemplateSet* DefaultSet(ai_cooked::AiAssetWorld& world,
                                          ObjectHandle brain) noexcept {
    // 묶음은 공유 값이 쥐므로 component 밖에서도 산다(주소만 비교한다).
    auto set = OnBrain(world, brain, [](BehaviorTreeComponent& value) noexcept {
        return value.DefaultTemplates();
    });
    return set ? set.Value().Get() : nullptr;
}

ObjectHandle SelfOf(World& world, ObjectHandle board, Name self) noexcept {
    auto value = world.With<BlackboardComponent>(
        board, [self](BlackboardComponent& bb) noexcept { return bb.GetValueAsObject(self); });
    return value ? value.Value() : ObjectHandle();
}

bool PossessPawn(World& world, ObjectHandle ai, ObjectHandle pawn) noexcept {
    return world
        .With<Controller>(ai, [&](Controller& value) noexcept { return value.Possess(pawn); })
        .IsOk();
}

} // namespace

// 6.6절: 등록이 기본 트리 로드를 요청하고, 대기 중에는 Actor가 시작하지 않으며, 대기 중
// StartLogic은 로드가 끝난 뒤 시작한다(Info). 같은 에셋의 두 component는 묶음 하나를 나눈다. 시작한
// 뒤 StartLogic은 Info 뒤 끝이다. 없는 id는 요청 Warning, 형식이 다른 에셋은 로드 Warning 뒤 돌릴
// 트리가 없다(Info).
TEST(BehaviorTreeAsset_DefaultTreeLoads) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    scene.packageKind = PackageKind::Cooked;

    // Guard: Root(sequence) [A] — 쿠킹 노드는 시험 기록이 없어 A는 바로 성공한다.
    const ObjectHandle tree = scene.Tree(GuardTree);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, scene.Node<ai_fixture::TestTask>(tree, "A")));
    const ObjectHandle board = scene.Board(GuardBoard);
    REQUIRE(!board.IsNull());
    ai_cooked::AiCookedScene cooked(scene.env, ManagerContextHigh);
    REQUIRE(cooked.Add(Move(scene.packages[0]), ai_bt_test::TreeIdBase + GuardTree));
    REQUIRE(cooked.Add(Move(scene.packages[1]), ai_bt_test::BoardIdBase + GuardBoard));
    REQUIRE(cooked.Publish());
    {
        ai_cooked::AiAssetWorld world;
        REQUIRE(world.Start(*cooked.manager));
        ObjectHandle actor;
        ObjectHandle brain;
        REQUIRE(SpawnBrain(world, ai_bt_test::TreeIdBase + GuardTree, actor, brain));
        CHECK(world.Loader()->IsPending(brain, ComponentBehaviorTreeAssetSlot));

        // 대기 중 StartLogic은 로드를 기다린다.
        StartLogic(world, brain);
        CHECK(logs.Count(LogLevel::Info, WaitsTemplate) == 1);
        CHECK(!Started(world, brain));
        REQUIRE(world.engine->RunFrame());
        REQUIRE(world.engine->RunFrame());
        CHECK(!world.Playing(actor));

        REQUIRE(cooked.Settle());
        CHECK(!world.Loader()->IsPending(brain, ComponentBehaviorTreeAssetSlot));
        const BehaviorTreeTemplateSet* first = DefaultSet(world, brain);
        REQUIRE(first != nullptr);
        CHECK(Started(world, brain));
        CHECK(OnBrain(world, brain, [&](BehaviorTreeComponent& value) noexcept {
            CHECK(value.CurrentTemplates().Get() == first);
            CHECK(value.RootTemplate() != nullptr && !value.RootTemplate()->Asset().IsNull());
        }));
        REQUIRE(world.engine->RunFrame());
        CHECK(world.Playing(actor));

        // 시작했으면 다시 시작하지 않는다.
        StartLogic(world, brain);
        CHECK(logs.Count(LogLevel::Info, SkippingTemplate) == 1);

        // 같은 에셋의 두 번째 component는 같은 묶음을 받고, StartLogic이 바로 시작한다.
        ObjectHandle secondActor;
        ObjectHandle second;
        REQUIRE(SpawnBrain(world, ai_bt_test::TreeIdBase + GuardTree, secondActor, second));
        REQUIRE(cooked.Settle());
        CHECK(DefaultSet(world, second) == first);
        StartLogic(world, second);
        CHECK(Started(world, second));
        CHECK(logs.Count(LogLevel::Info, WaitsTemplate) == 1);

        // 없는 id: 요청 Warning, 대기 없음, 돌릴 트리 없음.
        ObjectHandle missingActor;
        ObjectHandle missing;
        REQUIRE(SpawnBrain(world, ai_bt_test::TreeIdBase + MissingTree, missingActor, missing));
        CHECK(!world.Loader()->IsPending(missing, ComponentBehaviorTreeAssetSlot));
        CHECK(logs.Count(LogLevel::Warning, RequestFailedTemplate) == 1);
        StartLogic(world, missing);
        CHECK(logs.Count(LogLevel::Info, NotFoundTemplate) == 1);

        // 형식이 다른 에셋(blackboard): 로드 Warning 뒤 기다리던 StartLogic은 돌릴 트리가 없다.
        ObjectHandle wrongActor;
        ObjectHandle wrong;
        REQUIRE(SpawnBrain(world, ai_bt_test::BoardIdBase + GuardBoard, wrongActor, wrong));
        StartLogic(world, wrong);
        CHECK(logs.Count(LogLevel::Info, WaitsTemplate) == 2);
        REQUIRE(cooked.Settle());
        CHECK(logs.Count(LogLevel::Warning, LoadFailedTemplate) == 1);
        CHECK(logs.Count(LogLevel::Info, NotFoundTemplate) == 2);
        CHECK(DefaultSet(world, wrong) == nullptr);
        CHECK(!Started(world, wrong));
    }
}

// 기본 트리의 로드가 트리가 가리키는 쿠킹 사운드를 먼저 준비한다(Docs/Design/AudioSystem 3.60.4절):
// PlaySound 노드가 재생 스냅숏을 만들고 Warning이 없다.
TEST(BehaviorTreeAsset_DefaultTreePreparesSounds) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    scene.packageKind = PackageKind::Cooked;
    const Array<uint8> platform =
        engine_audio_test::ConstantPlatformData(scene.env.allocator, SoundLevel, SoundFrames);
    REQUIRE(!platform.IsEmpty());

    const ObjectHandle tree = scene.Tree(GuardTree);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    const ObjectHandle play = scene.Node<BtTaskPlaySound>(tree, "S");
    const ObjectHandle sound = scene.MakeAsset<SoundClip>(SoundAsset);
    SoundClip* clip = scene.Get<SoundClip>(sound);
    BtTaskPlaySound* task = scene.Get<BtTaskPlaySound>(play);
    REQUIRE(clip != nullptr && task != nullptr);
    asset_test::TestBulkSource bulk;
    clip->platformData = bulk.Add(1, platform.View());
    clip->channelCount = 1;
    clip->sampleRate = engine_audio_test::TestRate;
    clip->frameCount = SoundFrames;
    REQUIRE(scene.registry.SetReference(scene.access, play, task->soundToPlay, sound));
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, play));
    ai_cooked::AiCookedScene cooked(scene.env, ManagerContextHigh);
    REQUIRE(cooked.Add(Move(scene.packages[0]), ai_bt_test::TreeIdBase + GuardTree));
    REQUIRE(cooked.Add(Move(scene.packages[1]), SoundAsset, &bulk));
    REQUIRE(cooked.Publish());
    {
        engine_audio_test::HostOptionsScope options(engine_audio_test::DeterministicOptions(true));
        REQUIRE(options.Registered());
        const EngineSubsystemType audio[] = {AudioEngineSubsystemType()};
        ai_cooked::AiAssetWorld world(&scene.env.allocator);
        world.config.subsystems = Span<const EngineSubsystemType>(audio, 1);
        REQUIRE(world.Start(*cooked.manager));
        ObjectHandle actor;
        ObjectHandle brain;
        REQUIRE(SpawnBrain(world, ai_bt_test::TreeIdBase + GuardTree, actor, brain));
        REQUIRE(cooked.Settle());
        CHECK(DefaultSet(world, brain) != nullptr);
        CHECK(logs.Count(LogLevel::Warning, CantUseSoundTemplate) == 0);

        ObjectRegistry& registry = cooked.manager->Registry();
        auto package = cooked.manager->Loader().FindPackage(asset_test::FixedId(SoundAsset));
        REQUIRE(package);
        auto loaded = registry.FindObject(registry.OwnerAccess(), package.Value(), "");
        REQUIRE(loaded);
        const SoundClip* prepared = asset_test::Pointer<SoundClip>(registry, loaded.Value());
        CHECK(prepared != nullptr && prepared->HasCookedData());
    }
}

// 6.7절: Pawn이 바뀌면 blackboard의 SelfActor가 따라간다(UE SetPawn — Possess·다른 Pawn·UnPossess).
// 기본 blackboard가 Possess 뒤에 로드되어도 SelfActor는 Pawn이다.
TEST(AiController_PossessSetsSelfActor) {
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    scene.packageKind = PackageKind::Cooked;
    const ObjectHandle board = scene.Board(GuardBoard);
    REQUIRE(scene.AddKey(board, BlackboardData::SelfKeyName, BlackboardKeyKind::Object));
    const Name self = scene.N(BlackboardData::SelfKeyName);
    ai_cooked::AiCookedScene cooked(scene.env, ManagerContextHigh);
    REQUIRE(cooked.Add(Move(scene.packages[0]), ai_bt_test::BoardIdBase + GuardBoard));
    REQUIRE(cooked.Publish());
    {
        ai_cooked::AiAssetWorld world;
        REQUIRE(world.Start(*cooked.manager));
        World& current = world.Current();
        SoftObjectRef<BlackboardData> asset(world.allocator);
        REQUIRE(asset.TryAssign(asset_test::FixedId(ai_bt_test::BoardIdBase + GuardBoard),
                                StringView()));

        // 기본 blackboard 로드가 끝나기 전에 Possess한다.
        ObjectHandle ai;
        ObjectHandle blackboard;
        REQUIRE((SpawnWith<AiController, BlackboardComponent>(
            current, ai, blackboard, [&](BlackboardComponent& value) noexcept {
                return value.SetDefaultBlackboardAsset(asset).IsOk();
            })));
        auto first = current.SpawnActor<Pawn>();
        auto second = current.SpawnActor<Pawn>();
        REQUIRE(first && second);
        CHECK(world.Loader()->IsPending(blackboard, ComponentBlackboardAssetSlot));
        REQUIRE(PossessPawn(current, ai, first.Value()));
        auto chosen = current.With<AiController>(
            ai, [](AiController& value) noexcept { return value.Blackboard(); });
        CHECK(chosen && chosen.Value() == blackboard);

        // 늦게 온 사본도 SelfActor가 Pawn이다.
        REQUIRE(cooked.Settle());
        CHECK(SelfOf(current, blackboard, self) == first.Value());

        // 다른 Pawn·UnPossess를 따라간다.
        REQUIRE(PossessPawn(current, ai, second.Value()));
        CHECK(SelfOf(current, blackboard, self) == second.Value());
        CHECK(current.With<Controller>(ai, [](Controller& value) noexcept { value.UnPossess(); }));
        CHECK(SelfOf(current, blackboard, self).IsNull());
    }
}

} // namespace ai_default_asset_tests_file

} // namespace rocks::test
