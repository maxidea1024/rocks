#include "CookedAudioSceneTestSupport.h"

#include <AudioAssets/SoundPcm.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <World/Actor.generated.h>

// 컴포넌트 재생의 시작 자리 시험이다(Docs/Design/AudioSystem 3.63.15·3.63.16절 4). 앞뒤 크기가 다른
// 소리로 어디서 시작했는지 가린다.
using namespace rocks;

namespace audio_component_start_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_audio_test;

namespace {

constexpr uint64 ClipAsset = 1;
constexpr uint32 TotalFrames = TestRate * 4;
constexpr float TotalSeconds = 4.0f;
// 앞 절반과 뒤 절반의 크기다.
constexpr float EarlyLevel = 0.2f;
constexpr float LateLevel = 0.5f;
constexpr float LateSeconds = 2.5f;
// 끝까지 2400 frame이 남는 자리다.
constexpr float NearEndSeconds = 3.95f;

struct StartScene : CookedAudioScene {
    using CookedAudioScene::CookedAudioScene;

    bool Prepare() noexcept {
        if (!PrepareTypes()) {
            return false;
        }

        const Array<uint8> clip = ConstantPlatformData(env.allocator, LateLevel, TotalFrames);
        if (!AddClip(ClipAsset, clip.View(), TotalFrames) ||
            !StartWorld("AudioComponentStart", ClipAsset)) {
            return false;
        }

        auto actor = world->SpawnActorDeferred<Actor>();
        auto added = actor ? world->AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!added) {
            return false;
        }

        component = added.Value();
        return On([](AudioComponent& value) noexcept {
                   value.autoActivate = false;
                   value.allowSpatialization = false;
                   return true;
               }) &&
               world->FinishSpawning(actor.Value()).IsOk();
    }

    template <class Function>
    bool On(Function&& function) noexcept {
        return Ask<AudioComponent>(component, Forward<Function>(function));
    }

    // 뒤 절반이 더 큰 PCM을 쓴다. loopEnd가 0이 아니면 그 앞을 반복한다.
    bool UseSteppedSound(uint32 loopEnd = 0) noexcept {
        auto pcm = SoundPcm::TryAllocate(env.allocator, 1, TotalFrames, TestRate);
        if (!pcm) {
            return false;
        }

        Span<float> samples = pcm.Value()->MutableChannel(0);
        for (uint32 frame = 0; frame < TotalFrames; ++frame) {
            samples[frame] = frame < TotalFrames / 2 ? EarlyLevel : LateLevel;
        }

        const SoundSourceRef sound = MakeSound(
            env.allocator, SharedPtr<const SoundPcm>(Move(pcm.Value())), loopEnd != 0, 0, loopEnd);
        return sound.IsValid() &&
               On([&](AudioComponent& value) noexcept { return value.SetSound(sound).IsOk(); });
    }

    // 아직 로드하지 않은 clip 에셋을 가리킨다.
    bool UseClipAsset() noexcept {
        SoftObjectRef<SoundSource> asset(env.allocator);
        return asset.TryAssign(FixedId(ClipAsset), StringView()).IsOk() &&
               On([&](AudioComponent& value) noexcept {
                   return value.SetSoundAsset(asset).IsOk();
               });
    }

    ErrorCode PlayFromError(float seconds) noexcept {
        ErrorCode error = ErrorCode::None;
        CHECK(On([&](AudioComponent& value) noexcept {
            const Result<void> played = value.ScriptPlayFrom(seconds);
            error = played ? ErrorCode::None : played.Error();
            return true;
        }));
        return error;
    }

    AudioPlayState State() noexcept {
        AudioPlayState state = AudioPlayState::Stopped;
        CHECK(On([&](AudioComponent& value) noexcept {
            state = value.PlayState();
            return true;
        }));
        return state;
    }

    ObjectHandle component;
};

} // namespace

// 초로 준 자리와 frame으로 준 자리에서 시작한다.
TEST(EngineAudioComponentStart_StartsAtPosition) {
    AssetEnv env;
    StartScene scene(env);
    REQUIRE(scene.Prepare() && scene.UseSteppedSound());
    CHECK(scene.PlayFromError(0.0f) == ErrorCode::None);
    CHECK(scene.Hears(EarlyLevel));
    CHECK(scene.PlayFromError(LateSeconds) == ErrorCode::None);
    CHECK(scene.Hears(LateLevel));
    CHECK(scene.On([](AudioComponent& value) noexcept { return value.ScriptPlay().IsOk(); }));
    CHECK(scene.Hears(EarlyLevel));
    CHECK(scene.On(
        [](AudioComponent& value) noexcept { return value.Play(TotalFrames / 2).IsOk(); }));
    CHECK(scene.Hears(LateLevel));
}

// 받지 않는 자리는 오류고, 재생 중이던 소리는 그대로 남는다.
TEST(EngineAudioComponentStart_RejectedStartKeepsPlaying) {
    // 알림이 쓰므로 장면보다 오래 산다.
    uint32 finished = 0;
    AssetEnv env;
    StartScene scene(env);
    REQUIRE(scene.Prepare() && scene.UseSteppedSound());
    CHECK(scene.On([&](AudioComponent& value) noexcept {
        return value.playbackFinished.TryAddLambda([&finished]() noexcept { ++finished; }).IsOk();
    }));
    CHECK(scene.PlayFromError(0.0f) == ErrorCode::None);
    CHECK(scene.Hears(EarlyLevel));
    for (const float seconds : {-1.0f, TotalSeconds, 1000.0f, NumericLimits<float>::Max()}) {
        CHECK(scene.PlayFromError(seconds) == ErrorCode::InvalidArgument);
    }

    CHECK(scene.On([](AudioComponent& value) noexcept {
        return value.Play(TotalFrames).Error() == ErrorCode::InvalidArgument &&
               value.FadeIn(1.0f, 1.0f, TotalFrames).Error() == ErrorCode::InvalidArgument;
    }));
    CHECK(scene.State() == AudioPlayState::Playing);
    CHECK(scene.Hears(EarlyLevel));
    CHECK(finished == 0);
}

// 반복 구간의 끝을 넘은 자리와, 시작 위치가 없는 신호 버스 원본의 자리도 받지 않는다.
TEST(EngineAudioComponentStart_LoopEndAndSignal) {
    AssetEnv env;
    StartScene scene(env);
    REQUIRE(scene.Prepare() && scene.UseSteppedSound(TestRate));
    CHECK(scene.PlayFromError(0.5f) == ErrorCode::None);
    CHECK(scene.PlayFromError(1.0f) == ErrorCode::InvalidArgument);
    CHECK(scene.State() == AudioPlayState::Playing);

    SoundPlayable playable;
    playable.signalSource = true;
    playable.signalBus.key = 0x5b01;
    playable.signalBus.channels = 1;
    playable.signalChannels = 1;
    playable.looping = true;
    auto signal = SoundSourceRef::TryCreate(env.allocator, playable);
    REQUIRE(signal);
    CHECK(scene.On(
        [&](AudioComponent& value) noexcept { return value.SetSound(signal.Value()).IsOk(); }));
    CHECK(scene.PlayFromError(0.5f) == ErrorCode::InvalidArgument);
    CHECK(scene.PlayFromError(0.0f) == ErrorCode::None);
}

// 로드를 기다리는 재생은 로드가 끝난 뒤 자리를 구한다. 끝을 넘은 자리면 그때 끝난다.
TEST(EngineAudioComponentStart_PendingLoad) {
    AssetEnv env;
    StartScene scene(env);
    REQUIRE(scene.Prepare());
    CHECK(scene.UseClipAsset());
    CHECK(scene.PlayFromError(NearEndSeconds) == ErrorCode::None);
    CHECK(scene.State() == AudioPlayState::Playing);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LateLevel, 2));
    REQUIRE(scene.audio.Frames(TestRate / 10 / PumpFrames));
    CHECK(scene.State() == AudioPlayState::Stopped);
}

// 로드가 끝난 뒤에야 끝을 넘은 자리인 줄 알면 소리 없이 끝난다.
TEST(EngineAudioComponentStart_PendingPastEnd) {
    AssetEnv env;
    StartScene scene(env);
    REQUIRE(scene.Prepare());
    CHECK(scene.UseClipAsset());
    CHECK(scene.PlayFromError(TotalSeconds) == ErrorCode::None);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.State() == AudioPlayState::Stopped);
    CHECK(scene.Level(CookedSceneStartFrames) < CookedSceneLevelTolerance);
}

} // namespace audio_component_start_tests_file
