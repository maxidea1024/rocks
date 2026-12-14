#include <Ai/Tests/BehaviorTreeRunSupport.h>
#include <EngineAudio/Tests/AudioEngineTestSupport.h>

#include <Ai/BehaviorTree/Tasks/BtTaskPlayAnimation.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlayAnimation.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlaySound.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlaySound.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <AudioAssets/SoundClip.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Core/Text/StringBuilder.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

#include <string.h>

// AI4c2 시험이다(Docs/Design/AiRuntime 8.23절): PlayAnimation의 길이 기다림·loop·즉시 끝·0 길이·
// 중단 정리·로드 실패, PlaySound의 붙은 소리와 사라짐·오디오 없음·사운드 없음.
namespace rocks::test::ai_bt_run::ai_bt_media_node_tests_file {

// 시험 클립 에셋이다.
constexpr AssetId MediaClipAsset{Guid{0x4d45444941000000ull, 1}};
// 시험 클립 길이(초 — 15 frame)다.
constexpr float MediaClipSeconds = 0.25f;
// loop 시험이 지켜보는 frame 수다.
constexpr int MediaLoopFrames = 40;
// 소리 시험 PCM 길이(frame)와 크기다.
constexpr uint32 MediaSoundFrames = 4800;
constexpr float MediaSoundLevel = 0.25f;
// 시험 사운드 에셋 id다.
constexpr uint64 MediaSoundAssetId = 0x534f554e44ull;
constexpr uint64 MediaSilentAssetId = 0x534f554e45ull;
// 소리 시험 frame 상한이다.
constexpr uint32 MediaSoundWaitFrames = 64;
// 설명 비교 실패 글자 크기다.
constexpr usize MediaDescriptionBytes = 256;

constexpr const char* NoClipTemplate =
    "Behavior tree ({Asset}) task ({Node}) has no loaded animation clip";
constexpr const char* CantUseSoundTemplate =
    "Behavior tree ({Tree}) task ({Node}) can't use sound ({Sound}): {Error}";

void ExpectMediaDescription(const BehaviorTreeTemplateSet& set, StringView name,
                            StringView expected, int line) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    if (node != nullptr && node->StaticDescription(text) && text.View() == expected) {
        return;
    }

    char message[MediaDescriptionBytes]{};
    const StringView view = text.View();
    const usize bytes =
        view.ByteCount() < MediaDescriptionBytes - 1 ? view.ByteCount() : MediaDescriptionBytes - 1;
    memcpy(message, view.Data(), bytes);
    RecordFailure(node != nullptr ? message : "node not found", __FILE__, line);
}

uint32 MediaExecutions(const ai_bt_test::TreeEnv& scene, StringView name) noexcept {
    return scene.events.CountOf(name, ai_fixture::TestEventKind::Execute);
}

// controller가 가진 Pawn과 그 메시다.
struct MediaAgent {
    ObjectHandle controller;
    ObjectHandle pawn;
    ObjectHandle mesh;
};

// root SceneComponent를 가진 Pawn을 AiController가 Possess한 한 벌이다(withMesh면 SkeletalMesh를
// 더한다).
MediaAgent SpawnMediaAgent(World& world, bool withMesh) noexcept {
    MediaAgent agent;
    auto controller = world.SpawnActor<AiController>();
    auto pawn = world.SpawnActorDeferred<Pawn>();
    if (!controller || !pawn) {
        return agent;
    }

    auto root = world.AddComponent<SceneComponent>(pawn.Value());
    if (!root || !world.With<Actor>(pawn.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        })) {
        return agent;
    }

    if (withMesh) {
        auto mesh = world.AddComponent<SkeletalMeshComponent>(pawn.Value());
        if (!mesh) {
            return agent;
        }

        agent.mesh = mesh.Value();
    }

    if (!world.FinishSpawning(pawn.Value()) ||
        !world.With<Controller>(controller.Value(), [&](Controller& value) noexcept {
            return value.Possess(pawn.Value());
        })) {
        return agent;
    }

    agent.controller = controller.Value();
    agent.pawn = pawn.Value();
    return agent;
}

rocks::AnimationMode MeshMode(World& world, ObjectHandle mesh) noexcept {
    auto mode = world.With<SkeletalMeshComponent>(
        mesh, [](SkeletalMeshComponent& value) noexcept { return value.AnimationMode(); });
    return mode ? mode.Value() : rocks::AnimationMode::AnimationCustomMode;
}

bool MeshWantsClip(World& world, ObjectHandle mesh) noexcept {
    auto wants = world.With<SkeletalMeshComponent>(mesh, [](SkeletalMeshComponent& value) noexcept {
        return value.IsSingleNodeActive() && value.CurrentClip().asset == MediaClipAsset;
    });
    return wants && wants.Value();
}

// 클립 로드 통지 자리에 시험 사본을 넣는다.
bool ApplyMediaClip(World& world, ObjectHandle mesh,
                    const SharedPtr<const AnimationClipShared>& clip) noexcept {
    return static_cast<bool>(
        world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& value) noexcept {
            return value.ApplyLoadedClip(MediaClipAsset, clip);
        }));
}

SharedPtr<const AnimationClipShared> MakeMediaClip(Allocator& allocator, float seconds) noexcept {
    auto made = SharedPtr<AnimationClipShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    made.Value()->playLength = seconds;
    return SharedPtr<const AnimationClipShared>(Move(made.Value()));
}

// 8.21절: PlayAnimation은 클립 로드 뒤 길이가 지나면 끝나고 모드를 되돌리며, loop는 중단까지, 즉시
// 끝은 곧바로, 0 길이는 바로 Succeeded, 로드된 사본이 없으면 Failed다.
TEST(BtTaskPlayAnimation) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    // 트리마다 Root(selector) [Root2(sequence) [P, A], B]
    auto build = [&](uint64 id, bool withClip, bool looping, bool nonBlocking) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        const ObjectHandle body = scene.Node<BtSequence>(tree, "Body");
        CHECK(scene.SetRoot(tree, root));
        const ObjectHandle play = scene.Node<BtTaskPlayAnimation>(tree, "P");
        if (BtTaskPlayAnimation* data = scene.Get<BtTaskPlayAnimation>(play); data != nullptr) {
            if (withClip) {
                CHECK(data->animationToPlay.TryAssign(MediaClipAsset, {}));
            }

            data->looping.defaultValue = looping;
            data->nonBlocking.defaultValue = nonBlocking;
        }

        CHECK(scene.AddChild(root, body));
        CHECK(scene.AddChild(body, play));
        CHECK(scene.AddChild(body, MakeTask(scene, tree, "A")));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "B")));
        return scene.Build(tree);
    };
    auto blocking = build(1, true, false, false);
    auto looped = build(2, true, true, false);
    auto instant = build(3, true, false, true);
    auto empty = build(4, false, false, false);
    REQUIRE(blocking && looped && instant && empty);
    SystemAllocator allocator;
    String expected(allocator);
    REQUIRE(expected.TryAppend("BtTaskPlayAnimation: Anim:'"));
    char idText[MediaDescriptionBytes];
    FixedStringBuilder id{Span<char>(idText)};
    REQUIRE(id.TryAppendFormat("{}", MediaClipAsset));
    REQUIRE(expected.TryAppend(id.View()));
    REQUIRE(expected.TryAppend("' Looping:false NonBlocking:false"));
    ExpectMediaDescription(*blocking.Value(), "P", expected.View(), __LINE__);
    ExpectMediaDescription(*empty.Value(), "P",
                           "BtTaskPlayAnimation: Anim:'None' Looping:false NonBlocking:false",
                           __LINE__);
    const SharedPtr<const AnimationClipShared> clip = MakeMediaClip(allocator, MediaClipSeconds);
    const SharedPtr<const AnimationClipShared> zero = MakeMediaClip(allocator, 0.0f);
    REQUIRE(clip && zero);

    BtWorld world;
    REQUIRE(world.Start());
    World& current = world.Current();
    // 시험 World에는 component 에셋 loader가 없어 클립 요청이 대기하지 않는다(로드 실패와 같다).
    // 그래서 길이·loop 시험은 같은 클립을 먼저 올려 둔다(같은 클립 요청은 올린 사본을 그대로 쓴다).
    // 그때 이전 모드는 단일 노드라 끝나도 되돌리지 않는다(UE CleanUp — 애니메이션 그래프였을 때만).
    const MediaAgent agent = SpawnMediaAgent(current, true);
    REQUIRE(!agent.mesh.IsNull());
    CHECK(MeshMode(current, agent.mesh) == rocks::AnimationMode::AnimationBlueprint);
    auto preload = [&](ObjectHandle mesh,
                       const SharedPtr<const AnimationClipShared>& shared) noexcept {
        SoftObjectRef<AnimationAsset> reference(allocator);
        if (!reference.TryAssign(MediaClipAsset, {})) {
            return false;
        }

        auto played =
            current.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& value) noexcept {
                return value.PlayAnimation(reference, false);
            });
        return played && ApplyMediaClip(current, mesh, shared);
    };

    // 길이 기다림: 15 frame 뒤 A로 간다.
    REQUIRE(preload(agent.mesh, clip));
    const ObjectHandle brain = world.AddBrain(agent.controller);
    REQUIRE(world.StartTree(brain, blocking.Value()));
    int frames = 0;
    while (MediaExecutions(scene, "A") == 0 && frames < MediaLoopFrames) {
        world.Frames(1);
        ++frames;
    }

    CHECK(frames >= 14 && frames <= 17);
    CHECK(MediaExecutions(scene, "B") == 0);
    CHECK(MeshMode(current, agent.mesh) == rocks::AnimationMode::AnimationSingleNode);
    world.StopTree(brain);

    // loop: 길이가 지나도 끝나지 않고 멈출 때(중단)까지 InProgress다.
    scene.events.Clear();
    REQUIRE(world.StartTree(brain, looped.Value()));
    world.Frames(MediaLoopFrames);
    CHECK(MediaExecutions(scene, "A") == 0);
    CHECK(MediaExecutions(scene, "B") == 0);
    world.StopTree(brain);
    CHECK(MeshMode(current, agent.mesh) == rocks::AnimationMode::AnimationSingleNode);

    // 0 길이: 곧 Succeeded다.
    const MediaAgent zeroAgent = SpawnMediaAgent(current, true);
    REQUIRE(!zeroAgent.mesh.IsNull());
    REQUIRE(preload(zeroAgent.mesh, zero));
    scene.events.Clear();
    const ObjectHandle zeroBrain = world.AddBrain(zeroAgent.controller);
    REQUIRE(world.StartTree(zeroBrain, blocking.Value()));
    CHECK(world.RunUntil([&]() noexcept { return MediaExecutions(scene, "A") > 0; }, 3));
    world.StopTree(zeroBrain);

    // 즉시 끝: 사본 없이도 곧바로 A로 간다(단일 노드 모드는 남는다 — UE).
    const MediaAgent quick = SpawnMediaAgent(current, true);
    REQUIRE(!quick.mesh.IsNull());
    scene.events.Clear();
    const ObjectHandle quickBrain = world.AddBrain(quick.controller);
    REQUIRE(world.StartTree(quickBrain, instant.Value()));
    CHECK(world.RunUntil([&]() noexcept { return MediaExecutions(scene, "A") > 0; }, 3));
    CHECK(MeshMode(current, quick.mesh) == rocks::AnimationMode::AnimationSingleNode);
    world.StopTree(quickBrain);

    // 로드된 사본이 없으면 Warning 뒤 애니메이션 그래프 모드로 되돌리고 Failed라 B로 간다. 클립이
    // 없거나 메시가 없어도 B다.
    const MediaAgent unloaded = SpawnMediaAgent(current, true);
    REQUIRE(!unloaded.mesh.IsNull());
    scene.events.Clear();
    const ObjectHandle unloadedBrain = world.AddBrain(unloaded.controller);
    REQUIRE(world.StartTree(unloadedBrain, blocking.Value()));
    CHECK(world.RunUntil([&]() noexcept { return MediaExecutions(scene, "B") > 0; }));
    CHECK(logs.Count(LogLevel::Warning, NoClipTemplate) >= 1);
    CHECK(MeshMode(current, unloaded.mesh) == rocks::AnimationMode::AnimationBlueprint);
    world.StopTree(unloadedBrain);
    scene.events.Clear();
    REQUIRE(world.StartTree(unloadedBrain, empty.Value()));
    CHECK(world.RunUntil([&]() noexcept { return MediaExecutions(scene, "B") > 0; }));
    world.StopTree(unloadedBrain);
    const MediaAgent meshless = SpawnMediaAgent(current, false);
    REQUIRE(!meshless.pawn.IsNull());
    scene.events.Clear();
    const ObjectHandle meshlessBrain = world.AddBrain(meshless.controller);
    REQUIRE(world.StartTree(meshlessBrain, blocking.Value()));
    CHECK(world.RunUntil([&]() noexcept { return MediaExecutions(scene, "B") > 0; }));
}

// 8.21절: PlaySound는 Pawn root에 붙은 소리를 내고 곧바로 끝나며 그 component는 재생이 끝나면
// 사라진다. World 오디오가 없거나 사운드가 없거나 스냅숏을 못 만들었으면 Failed다.
TEST(BtTaskPlaySound) {
    // PCM은 scene 사운드 에셋과 template 스냅숏이 쥐므로 그것들보다 오래 사는 allocator에 둔다.
    SystemAllocator pcmAllocator;
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    engine_audio_test::AudioEngine fixture(engine_audio_test::DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SharedPtr<const SoundPcm> pcm =
        engine_audio_test::MakeConstantPcm(pcmAllocator, MediaSoundLevel, MediaSoundFrames);
    const ObjectHandle sound = scene.MakeAsset<SoundClip>(MediaSoundAssetId);
    const ObjectHandle silent = scene.MakeAsset<SoundClip>(MediaSilentAssetId);
    REQUIRE(!sound.IsNull() && !silent.IsNull());
    REQUIRE(
        asset_test::WithBorrow<SoundClip>(scene.registry, sound, [&](SoundClip& value) noexcept {
            return value.SetPcm(pcm).IsOk();
        }));
    // 트리마다 Root(selector) [Body(sequence) [S, A], B]
    auto build = [&](uint64 id, ObjectHandle asset) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        const ObjectHandle body = scene.Node<BtSequence>(tree, "Body");
        CHECK(scene.SetRoot(tree, root));
        const ObjectHandle play = scene.Node<BtTaskPlaySound>(tree, "S");
        if (!asset.IsNull()) {
            CHECK(asset_test::WithBorrow<BtTaskPlaySound>(
                scene.registry, play, [&](BtTaskPlaySound& data) noexcept {
                    return scene.registry.SetReference(scene.access, play, data.soundToPlay, asset)
                        .IsOk();
                }));
        }

        CHECK(scene.AddChild(root, body));
        CHECK(scene.AddChild(body, play));
        CHECK(scene.AddChild(body, MakeTask(scene, tree, "A")));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "B")));
        return scene.Build(tree);
    };
    auto audible = build(1, sound);
    auto none = build(2, ObjectHandle{});
    auto broken = build(3, silent);
    REQUIRE(audible && none && broken);
    ExpectMediaDescription(*none.Value(), "S", "BtTaskPlaySound: 'None'", __LINE__);
    CHECK(logs.Count(LogLevel::Warning, CantUseSoundTemplate) == 1);

    WorldSubsystemType subsystems[] = {AudioWorldSubsystem::Type()};
    WorldCreateDesc desc;
    desc.name = "BtSoundTest";
    desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
    auto created = fixture.engine.CreateWorld(desc);
    REQUIRE(created);
    World& world = *created.Value();
    const MediaAgent agent = SpawnMediaAgent(world, false);
    REQUIRE(!agent.pawn.IsNull());
    auto rootOf =
        world.With<Actor>(agent.pawn, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(rootOf);
    auto brain = world.AddComponent<BehaviorTreeComponent>(agent.controller);
    REQUIRE(brain);
    auto start = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set) noexcept {
        scene.events.Clear();
        return world.With<BehaviorTreeComponent>(
            brain.Value(), [&](BehaviorTreeComponent& value) noexcept {
                return value.StartTree(set, BtExecutionMode::Looped);
            });
    };
    auto stop = [&]() noexcept {
        (void)world.With<BehaviorTreeComponent>(
            brain.Value(), [](BehaviorTreeComponent& value) noexcept { value.StopTree(); });
    };
    auto runUntil = [&](StringView name) noexcept {
        for (uint32 frame = 0; frame < MediaSoundWaitFrames; ++frame) {
            if (MediaExecutions(scene, name) > 0) {
                return true;
            }

            if (!fixture.Frames(1)) {
                return false;
            }
        }

        return MediaExecutions(scene, name) > 0;
    };

    // 소리: S가 붙은 component를 만들고 A로 간다. component는 재생이 끝나면 사라진다.
    REQUIRE(start(audible.Value()));
    REQUIRE(runUntil("A"));
    stop();
    const ObjectHandle spoken = world.FindComponent<AudioComponent>(agent.pawn);
    REQUIRE(!spoken.IsNull());
    auto attached = world.With<AudioComponent>(spoken, [&](AudioComponent& value) noexcept {
        return value.Parent() == rootOf.Value() && value.autoDestroy;
    });
    CHECK(attached && attached.Value());
    bool gone = false;
    for (uint32 frame = 0; frame < MediaSoundWaitFrames && !gone; ++frame) {
        REQUIRE(fixture.Frames(1));
        gone = world.FindComponent<AudioComponent>(agent.pawn).IsNull();
    }

    CHECK(gone);
    CHECK(MediaExecutions(scene, "B") == 0);

    // 사운드가 없거나 스냅숏을 못 만들었으면 B로 간다.
    REQUIRE(start(none.Value()));
    CHECK(runUntil("B"));
    stop();
    REQUIRE(start(broken.Value()));
    CHECK(runUntil("B"));
    stop();
    CHECK(world.FindComponent<AudioComponent>(agent.pawn).IsNull());
    REQUIRE(fixture.engine.DestroyWorld(&world));

    // World 오디오가 없으면(시험·서버) 로그 없이 Failed라 B로 간다.
    BtWorld plain;
    REQUIRE(plain.Start());
    const MediaAgent mute = SpawnMediaAgent(plain.Current(), false);
    REQUIRE(!mute.controller.IsNull());
    const ObjectHandle muteBrain = plain.AddBrain(mute.controller);
    scene.events.Clear();
    REQUIRE(plain.StartTree(muteBrain, audible.Value()));
    CHECK(plain.RunUntil([&]() noexcept { return MediaExecutions(scene, "B") > 0; }));
    CHECK(MediaExecutions(scene, "A") == 0);
}

} // namespace rocks::test::ai_bt_run::ai_bt_media_node_tests_file
