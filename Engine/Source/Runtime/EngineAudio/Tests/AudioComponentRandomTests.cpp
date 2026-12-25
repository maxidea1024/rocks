#include "AudioEngineTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AU11g1 컴포넌트의 무작위 음량과 피치 시험이다(Docs/Design/AudioSystem 3.63.15·3.63.16절 1).
// 재생에 실린 값은 재생 스냅숏으로 본다.
namespace rocks::engine_audio_test::audio_component_random_tests_file {

namespace {

// 명령이 스냅숏에 보이기까지 넉넉한 프레임 수다(ramp 포함).
constexpr uint32 SettleFrames = 6;
constexpr float Tolerance = 0.001f;

struct Values {
    float volume = -1.0f;
    float pitch = -1.0f;

    bool Near(const Values& other) const noexcept {
        return math::Abs(volume - other.volume) < Tolerance &&
               math::Abs(pitch - other.pitch) < Tolerance;
    }
};

struct Scene {
    Scene() noexcept : fixture(DeterministicOptions(true)) {
        subsystems[0] = AudioWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "AudioComponentRandom";
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.kind = WorldKind::Game;
        desc.beginPlay = true;
        auto created = fixture.initialized ? fixture.engine.CreateWorld(desc)
                                           : Result<World*>::Failure(ErrorCode::NotReady);
        world = created ? created.Value() : nullptr;
        audio = world != nullptr ? world->GetSubsystem<AudioWorldSubsystem>() : nullptr;
        auto actor = world != nullptr ? world->SpawnActorDeferred<Actor>()
                                      : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        auto added = actor ? world->AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        if (!added || audio == nullptr || !fixture.audio->BeginInspection()) {
            return;
        }

        component = added.Value();
        ready =
            On([&](AudioComponent& value) noexcept {
                value.autoActivate = false;
                return value
                    .SetSound(MakeSound(fixture.allocator,
                                        MakeConstantPcm(fixture.allocator, 0.2f, TestRate), true))
                    .IsOk();
            }) &&
            world->FinishSpawning(actor.Value()).IsOk();
    }

    ~Scene() noexcept {
        if (fixture.audio != nullptr && fixture.audio->IsInspecting()) {
            fixture.audio->EndInspection();
        }
    }

    template <class Function>
    bool On(Function&& function) noexcept {
        bool result = false;
        const bool found =
            world
                ->With<AudioComponent>(
                    component, [&](AudioComponent& value) noexcept { result = function(value); })
                .IsOk();
        return found && result;
    }

    void Ranges(float volumeMin, float volumeMax, float pitchMin, float pitchMax) noexcept {
        CHECK(On([&](AudioComponent& value) noexcept {
            value.volumeRandomMin = volumeMin;
            value.volumeRandomMax = volumeMax;
            value.pitchRandomMin = pitchMin;
            value.pitchRandomMax = pitchMax;
            return true;
        }));
    }

    // 지금 재생에 실린 값이다(없으면 음수).
    Values Current() noexcept {
        Values values;
        CHECK(fixture.Frames(SettleFrames));
        PlaybackHandle handle;
        CHECK(On([&](AudioComponent& value) noexcept {
            handle = value.Playback();
            return true;
        }));
        for (const AudioPlaybackSnapshot& playback : fixture.audio->PlaybackSnapshots()) {
            if (playback.handle == handle) {
                values.volume = playback.volume;
                values.pitch = playback.pitch;
            }
        }

        return values;
    }

    Values Play() noexcept {
        CHECK(On([](AudioComponent& value) noexcept { return value.Play().IsOk(); }));
        return Current();
    }

    AudioEngine fixture;
    WorldSubsystemType subsystems[1];
    World* world = nullptr;
    AudioWorldSubsystem* audio = nullptr;
    ObjectHandle component;
    bool ready = false;
};

} // namespace

// 기본 범위는 배수를 바꾸지 않는다.
TEST(EngineAudioWorld_ComponentRandomDefaultKeepsMultipliers) {
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.SetVolumeMultiplier(0.5f).IsOk() && audio.SetPitchMultiplier(1.25f).IsOk();
    }));
    CHECK(scene.Play().Near(Values{0.5f, 1.25f}));
    CHECK(scene.Play().Near(Values{0.5f, 1.25f}));
}

// Play마다 범위 안에서 새 값을 뽑는다. min과 max를 뒤집어도 같은 범위다.
TEST(EngineAudioWorld_ComponentRandomPicksPerPlay) {
    Scene scene;
    REQUIRE(scene.ready);
    for (const bool swapped : {false, true}) {
        if (swapped) {
            scene.Ranges(0.6f, 0.2f, 1.5f, 0.8f);
        } else {
            scene.Ranges(0.2f, 0.6f, 0.8f, 1.5f);
        }

        Values last;
        for (uint32 play = 0; play < 8; ++play) {
            const Values now = scene.Play();
            CHECK(now.volume >= 0.2f - Tolerance && now.volume <= 0.6f + Tolerance);
            CHECK(now.pitch >= 0.8f - Tolerance && now.pitch <= 1.5f + Tolerance);
            CHECK(!now.Near(last));
            last = now;
        }
    }
}

// 같은 seed는 같은 값을 낸다.
TEST(EngineAudioWorld_ComponentRandomSeedRepeats) {
    Scene scene;
    REQUIRE(scene.ready);
    scene.Ranges(0.1f, 1.0f, 0.5f, 2.0f);
    scene.audio->SetRandomSeed(7);
    const Values first = scene.Play();
    const Values second = scene.Play();
    CHECK(!first.Near(second));
    scene.audio->SetRandomSeed(7);
    CHECK(scene.Play().Near(first));
    CHECK(scene.Play().Near(second));
    scene.audio->SetRandomSeed(8);
    CHECK(!scene.Play().Near(first));
}

// 재생 중 배수를 바꿔도 뽑은 값이 남고, 피치는 허용 범위로 자른다.
TEST(EngineAudioWorld_ComponentRandomKeptAcrossMultipliers) {
    Scene scene;
    REQUIRE(scene.ready);
    // 두 값이 같으면 늘 그 값이다.
    scene.Ranges(0.5f, 0.5f, 1.5f, 1.5f);
    CHECK(scene.Play().Near(Values{0.5f, 1.5f}));
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.SetVolumeMultiplier(0.4f).IsOk() && audio.SetPitchMultiplier(0.8f).IsOk();
    }));
    CHECK(scene.Current().Near(Values{0.2f, 1.2f}));
    CHECK(scene.On(
        [](AudioComponent& audio) noexcept { return audio.SetPitchMultiplier(2.0f).IsOk(); }));
    CHECK(scene.Current().Near(Values{0.2f, audio::MaxPitch}));
    // 다음 재생도 자른 값으로 시작한다.
    CHECK(scene.Play().Near(Values{0.2f, audio::MaxPitch}));
}

// 범위 밖 값으로는 재생하지 않고, 앞 재생은 그대로 둔다.
TEST(EngineAudioWorld_ComponentRandomRejectsBadRange) {
    Scene scene;
    REQUIRE(scene.ready);
    const Values before = scene.Play();
    const auto rejects = [&](float volumeMin, float volumeMax, float pitchMin,
                             float pitchMax) noexcept {
        scene.Ranges(volumeMin, volumeMax, pitchMin, pitchMax);
        return scene.On([](AudioComponent& audio) noexcept {
            return audio.Play().Error() == ErrorCode::InvalidArgument;
        });
    };
    const float infinity = platform::BitCast<float>(uint32{0x7f800000u});
    CHECK(rejects(-0.1f, 1.0f, 1.0f, 1.0f));
    CHECK(rejects(1.0f, audio::MaxVoiceGain * 2.0f, 1.0f, 1.0f));
    CHECK(rejects(1.0f, infinity, 1.0f, 1.0f));
    CHECK(rejects(1.0f, 1.0f, audio::MinPitch * 0.5f, 1.0f));
    CHECK(rejects(1.0f, 1.0f, 1.0f, infinity));
    CHECK(scene.Current().Near(before));
}

} // namespace rocks::engine_audio_test::audio_component_random_tests_file
