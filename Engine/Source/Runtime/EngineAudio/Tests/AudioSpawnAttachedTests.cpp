#include "AudioEngineTestSupport.h"

#include <Base/NumericLimits.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

// SpawnSoundAttached·autoDestroy 시험이다(Docs/Design/AudioSystem 3.35.8절 개정 170): root에 붙은
// component가 재생하고 끝나면 사라진다, 다시 재생하면 남는다, 잘못된 입력과 엔진 오디오 없음.
namespace rocks::engine_audio_test::audio_spawn_attached_tests_file {

// 시험 소리 길이(frame)다(짧아 몇 frame 안에 끝난다).
constexpr uint32 ShortSoundFrames = 480;
// 시험 소리 크기다.
constexpr float SpawnSoundLevel = 0.25f;
// component가 사라지기를 기다리는 frame 상한이다.
constexpr uint32 SpawnWaitFrames = 64;

struct SpawnWorld {
    explicit SpawnWorld(AudioEngine& fixture) noexcept : engine(fixture) {
        subsystems[0] = AudioWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "AudioSpawnTest";
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        auto created = fixture.engine.CreateWorld(desc);
        world = created ? created.Value() : nullptr;
        audio = world != nullptr ? world->GetSubsystem<AudioWorldSubsystem>() : nullptr;
    }

    // root SceneComponent를 가진 Actor다(root handle).
    ObjectHandle SpawnRooted(ObjectHandle& actorOut) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        (void)world->With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
            scene.SetMobility(ComponentMobility::Movable);
        });
        (void)world->With<Actor>(actor.Value(), [&](Actor& owner) noexcept {
            return owner.SetRootComponent(root.Value());
        });
        if (!world->FinishSpawning(actor.Value())) {
            return {};
        }

        actorOut = actor.Value();
        return root.Value();
    }

    bool Alive(ObjectHandle component) noexcept {
        return static_cast<bool>(
            world->With<AudioComponent>(component, [](AudioComponent&) noexcept { return true; }));
    }

    // component가 사라질 때까지 frame을 돌린다(상한이면 거짓).
    bool RunUntilGone(ObjectHandle component) noexcept {
        for (uint32 frame = 0; frame < SpawnWaitFrames; ++frame) {
            if (!Alive(component)) {
                return true;
            }

            if (!engine.Frames(1)) {
                return false;
            }
        }

        return !Alive(component);
    }

    AudioEngine& engine;
    WorldSubsystemType subsystems[1];
    World* world = nullptr;
    AudioWorldSubsystem* audio = nullptr;
};

// root에 붙어 재생하고, 짧은 소리가 끝나면 component가 사라진다.
TEST(EngineAudioWorld_SpawnSoundAttachedAutoDestroys) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SpawnWorld scope(fixture);
    REQUIRE(scope.world != nullptr && scope.audio != nullptr);
    ObjectHandle actor;
    const ObjectHandle root = scope.SpawnRooted(actor);
    REQUIRE(!root.IsNull());
    const SharedPtr<const SoundPcm> pcm =
        MakeConstantPcm(fixture.allocator, SpawnSoundLevel, ShortSoundFrames);
    const SoundSourceRef sound = MakeSound(fixture.allocator, pcm, false);
    REQUIRE(sound.IsValid());

    auto spawned = scope.audio->SpawnSoundAttached(root, sound);
    REQUIRE(spawned);
    const ObjectHandle component = spawned.Value();
    bool checked = false;
    REQUIRE(scope.world->With<AudioComponent>(component, [&](AudioComponent& audio) noexcept {
        checked = audio.GetOwner() == actor && audio.Parent() == root && audio.autoDestroy &&
                  !audio.autoActivate && audio.Playback().IsValid();
    }));
    CHECK(checked);
    CHECK(scope.RunUntilGone(component));
    REQUIRE(fixture.RunUntilIdle());
}

// 다시 재생하면 앞 재생의 끝에 남고, 마지막 재생이 멈추면 사라진다.
TEST(EngineAudioWorld_AutoDestroyKeepsReplayedComponent) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SpawnWorld scope(fixture);
    REQUIRE(scope.world != nullptr && scope.audio != nullptr);
    ObjectHandle actor;
    const ObjectHandle root = scope.SpawnRooted(actor);
    REQUIRE(!root.IsNull());
    const SharedPtr<const SoundPcm> pcm =
        MakeConstantPcm(fixture.allocator, SpawnSoundLevel, ShortSoundFrames);
    const SoundSourceRef looped = MakeSound(fixture.allocator, pcm, true);
    auto spawned = scope.audio->SpawnSoundAttached(root, looped);
    REQUIRE(spawned);
    const ObjectHandle component = spawned.Value();
    REQUIRE(fixture.Frames(3));
    REQUIRE(scope.world->With<AudioComponent>(
        component, [](AudioComponent& audio) noexcept { return audio.Play(); }));
    REQUIRE(fixture.Frames(6));
    CHECK(scope.Alive(component));
    REQUIRE(scope.world->With<AudioComponent>(
        component, [](AudioComponent& audio) noexcept { audio.Stop(); }));
    CHECK(scope.RunUntilGone(component));
    REQUIRE(fixture.RunUntilIdle());
}

// 자리와 음량, 음높이를 정하면 그 자리에서 시작해 부모를 따라간다. 범위를 벗어난 값은 거절한다.
TEST(EngineAudioWorld_SpawnSoundAttachedWithOptions) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SpawnWorld scope(fixture);
    REQUIRE(scope.world != nullptr && scope.audio != nullptr);
    ObjectHandle actor;
    const ObjectHandle root = scope.SpawnRooted(actor);
    REQUIRE(!root.IsNull());
    const auto place = [&](const Vec3d& location, const Vec3d& scale) noexcept {
        return static_cast<bool>(
            scope.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeTransform(Transform(Quatd::Identity(), location, scale));
            }));
    };
    REQUIRE(place(Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    const SharedPtr<const SoundPcm> pcm =
        MakeConstantPcm(fixture.allocator, SpawnSoundLevel, ShortSoundFrames);
    const SoundSourceRef sound = MakeSound(fixture.allocator, pcm, false);

    SoundAttachOptions options;
    options.socket = "Muzzle";
    options.place = Transform(Quatd::Identity(), Vec3d(14.0, 2.0, 0.0), Vec3d::One());
    options.volume = 0.5f;
    options.pitch = 1.5f;
    auto spawned = scope.audio->SpawnSoundAttached(root, sound, options);
    REQUIRE(spawned);
    const auto isAt = [&](const Vec3d& expected) noexcept {
        bool matches = false;
        (void)scope.world->With<AudioComponent>(
            spawned.Value(), [&](AudioComponent& audio) noexcept {
                matches = (audio.WorldLocation() - expected).Length() < 1e-6 &&
                          audio.volumeMultiplier == 0.5f && audio.pitchMultiplier == 1.5f &&
                          audio.AttachSocketName() == "Muzzle";
            });
        return matches;
    };
    CHECK(isAt(Vec3d(14.0, 2.0, 0.0)));
    REQUIRE(place(Vec3d(110.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    CHECK(isAt(Vec3d(114.0, 2.0, 0.0)));

    SoundAttachOptions loud;
    loud.volume = audio::MaxVoiceGain + 1.0f;
    CHECK(scope.audio->SpawnSoundAttached(root, sound, loud).Error() == ErrorCode::InvalidArgument);
    SoundAttachOptions low;
    low.pitch = 0.0f;
    CHECK(scope.audio->SpawnSoundAttached(root, sound, low).Error() == ErrorCode::InvalidArgument);
    // 거절한 것은 컴포넌트를 남기지 않는다.
    ObjectHandle quiet;
    const ObjectHandle quietRoot = scope.SpawnRooted(quiet);
    REQUIRE(!quietRoot.IsNull());
    CHECK(scope.audio->SpawnSoundAttached(quietRoot, sound, loud).Error() ==
          ErrorCode::InvalidArgument);
    const ObjectHandle left = scope.world->FindComponent<AudioComponent>(quiet);
    CHECK(left.IsNull() || scope.world->IsPendingDestroy(left));
    REQUIRE(fixture.RunUntilIdle());
}

TEST(EngineAudio_MixFramesOfSeconds) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioEngineSubsystem& mixer = *fixture.audio;
    CHECK(mixer.MixFramesOf(0.5) == TestRate / 2);
    CHECK(mixer.MixFramesOf(0.0) == 0 && mixer.MixFramesOf(-1.0) == 0);
    CHECK(mixer.MixFramesOf(platform::PlatformMath::QuietNaN<double>()) == 0);
    CHECK(mixer.MixFramesOf(1e12) == NumericLimits<uint32>::Max());
}

// 장치가 없으면 기본 rate로 센다.
TEST(EngineAudio_MixFramesWithoutADevice) {
    AudioEngine fixture(DeterministicOptions(false));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->MixFramesOf(1.0) == audio::DefaultMixSampleRate);
}

// 빈 사운드·SceneComponent가 아닌 대상은 InvalidArgument, 엔진 오디오가 없으면 NotReady이고 더한
// component를 남기지 않는다.
TEST(EngineAudioWorld_SpawnSoundAttachedRejects) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SpawnWorld scope(fixture);
    REQUIRE(scope.world != nullptr && scope.audio != nullptr);
    ObjectHandle actor;
    const ObjectHandle root = scope.SpawnRooted(actor);
    REQUIRE(!root.IsNull());
    const SharedPtr<const SoundPcm> pcm =
        MakeConstantPcm(fixture.allocator, SpawnSoundLevel, ShortSoundFrames);
    const SoundSourceRef sound = MakeSound(fixture.allocator, pcm, false);
    CHECK(scope.audio->SpawnSoundAttached(root, SoundSourceRef{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scope.audio->SpawnSoundAttached(actor, sound).Error() == ErrorCode::InvalidArgument);
    CHECK(scope.audio->SpawnSoundAttached(ObjectHandle{}, sound).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scope.world->FindComponent<AudioComponent>(actor).IsNull());

    SystemAllocator allocator;
    Engine engine(allocator);
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    REQUIRE(engine.Initialize(config));
    const WorldSubsystemType subsystems[] = {AudioWorldSubsystem::Type()};
    WorldCreateDesc desc;
    desc.name = "NoAudioSpawn";
    desc.subsystems = subsystems;
    auto silent = engine.CreateWorld(desc);
    REQUIRE(silent);
    World& world = *silent.Value();
    auto owner = world.SpawnActor<Actor>();
    REQUIRE(owner);
    auto silentRoot = world.AddComponent<SceneComponent>(owner.Value());
    REQUIRE(silentRoot);
    auto* audio = world.GetSubsystem<AudioWorldSubsystem>();
    REQUIRE(audio != nullptr);
    CHECK(audio->SpawnSoundAttached(silentRoot.Value(), sound).Error() == ErrorCode::NotReady);
    // 파괴 요청은 frame 끝에 회수된다.
    REQUIRE(engine.RunFrame());
    CHECK(world.FindComponent<AudioComponent>(owner.Value()).IsNull());
    REQUIRE(engine.Shutdown());
}

} // namespace rocks::engine_audio_test::audio_spawn_attached_tests_file
