#include "AudioEngineTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AU11c 컴포넌트의 재생 상태와 알림 시험이다(Docs/Design/AudioSystem 3.63.8절 6·7): 상태가 바뀔
// 때마다 한 번 알리는지, 끝 알림이 오는 때와 오지 않는 때, 알림 안에서 다시 재생하기와 파괴하기,
// 가상 알림. 로드를 기다리는 재생의 페이드는 AudioComponentSoundTests.cpp가 본다. Inline 제어 +
// Manual 렌더로 프레임만으로 순서를 만든다.
namespace rocks::engine_audio_test::audio_component_play_state_tests_file {

namespace {

constexpr uint32 LongFrames = TestRate;
constexpr uint32 ShortFrames = PumpFrames * 4;
constexpr float FrameSeconds = static_cast<float>(PumpFrames) / static_cast<float>(TestRate);
// 명령의 결과가 게임에 돌아오기까지 넉넉한 프레임 수다.
constexpr uint32 SettleFrames = 6;
// 짧은 소리가 끝나고 정리될 때까지의 프레임 수다.
constexpr uint32 EndFrames = 16;

struct Scene {
    Scene() noexcept
        : fixture(DeterministicOptions(true)), states(fixture.allocator),
          virtualStates(fixture.allocator) {
        subsystems[0] = AudioWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "AudioComponentPlayState";
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.kind = WorldKind::Game;
        desc.beginPlay = true;
        auto created = fixture.initialized ? fixture.engine.CreateWorld(desc)
                                           : Result<World*>::Failure(ErrorCode::NotReady);
        world = created ? created.Value() : nullptr;
        auto actor = world != nullptr ? world->SpawnActorDeferred<Actor>()
                                      : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        auto added = actor ? world->AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        if (!added) {
            return;
        }

        component = added.Value();
        shortSound = Sound(ShortFrames, false);
        loop = Sound(LongFrames, true);
        ready = On([&](AudioComponent& audio) noexcept {
                    audio.autoActivate = false;
                    return audio.SetSound(shortSound).IsOk() &&
                           audio.playStateChanged
                               .TryAddLambda([this](AudioPlayState state) noexcept {
                                   (void)states.TryPushBack(state);
                               })
                               .IsOk() &&
                           audio.playbackFinished.TryAddLambda([this]() noexcept { OnFinished(); })
                               .IsOk() &&
                           audio.virtualizationChanged
                               .TryAddLambda([this](bool isVirtual) noexcept {
                                   (void)virtualStates.TryPushBack(isVirtual);
                               })
                               .IsOk();
                }) &&
                world->FinishSpawning(actor.Value()).IsOk();
    }

    SoundSourceRef Sound(uint32 frames, bool looping,
                         const Optional<SoundAttenuation>& attenuation = {}) noexcept {
        return MakeSound(fixture.allocator, MakeConstantPcm(fixture.allocator, 0.2f, frames),
                         looping, 0, 0, attenuation);
    }

    void OnFinished() noexcept {
        ++finished;
        // 끝 알림은 상태 알림보다 먼저 온다.
        statesAtFinish = states.Size();
        if (replays != 0) {
            --replays;
            CHECK(On([](AudioComponent& audio) noexcept { return audio.Play().IsOk(); }));
        }

        if (destroyOnFinish) {
            CHECK(On([](AudioComponent& audio) noexcept { return audio.Destroy().IsOk(); }));
        }
    }

    template <class Function>
    bool On(Function&& function) noexcept {
        bool result = false;
        const bool found =
            world
                ->With<AudioComponent>(
                    component, [&](AudioComponent& audio) noexcept { result = function(audio); })
                .IsOk();
        return found && result;
    }

    bool Alive() noexcept {
        return On([](AudioComponent&) noexcept { return true; });
    }

    bool Is(AudioPlayState state) noexcept {
        return On([&](AudioComponent& audio) noexcept { return audio.PlayState() == state; });
    }

    // 지금까지 온 상태 알림이 expected와 같은지 보고 비운다.
    bool Took(std::initializer_list<AudioPlayState> expected) noexcept {
        bool same = states.Size() == expected.size();
        usize index = 0;
        for (const AudioPlayState state : expected) {
            same = same && states[index] == state;
            ++index;
        }

        states.Clear();
        return same;
    }

    AudioEngine fixture;
    WorldSubsystemType subsystems[1];
    World* world = nullptr;
    ObjectHandle component;
    SoundSourceRef shortSound;
    SoundSourceRef loop;
    Array<AudioPlayState> states;
    Array<bool> virtualStates;
    uint32 finished = 0;
    usize statesAtFinish = 0;
    uint32 replays = 0;
    bool destroyOnFinish = false;
    bool ready = false;
};

} // namespace

// 자연 끝: Playing → 끝 알림 → Stopped.
TEST(EngineAudioWorld_ComponentPlayStateNaturalEnd) {
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Is(AudioPlayState::Stopped));
    CHECK(scene.On([](AudioComponent& audio) noexcept { return audio.Play().IsOk(); }));
    CHECK(scene.Is(AudioPlayState::Playing));
    CHECK(scene.states.Size() == 1);
    REQUIRE(scene.fixture.Frames(EndFrames));
    CHECK(scene.finished == 1);
    CHECK(scene.statesAtFinish == 1);
    CHECK(scene.Took({AudioPlayState::Playing, AudioPlayState::Stopped}));
    CHECK(scene.Alive());
}

// 페이드와 일시정지: 조건이 겹치면 테이블 위쪽 값이 이긴다.
TEST(EngineAudioWorld_ComponentPlayStateFadesAndPause) {
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.loop).IsOk() && audio.FadeIn(FrameSeconds * 10.0f).IsOk();
    }));
    CHECK(scene.Took({AudioPlayState::FadingIn}));
    CHECK(scene.On([](AudioComponent& audio) noexcept { return audio.SetPaused(true).IsOk(); }));
    REQUIRE(scene.fixture.Frames(40));
    CHECK(scene.Took({AudioPlayState::Paused}));
    CHECK(scene.On([](AudioComponent& audio) noexcept { return audio.SetPaused(false).IsOk(); }));
    CHECK(scene.Took({AudioPlayState::FadingIn}));
    REQUIRE(scene.fixture.Frames(20));
    CHECK(scene.Took({AudioPlayState::Playing}));

    // 크기만 바꾸거나 무시되는 페이드 아웃은 상태를 바꾸지 않는다.
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.AdjustVolume(0.0f, 0.5f).IsOk() && audio.FadeOut(1.0f, 0.5f).IsOk() &&
               audio.PlayState() == AudioPlayState::Playing;
    }));
    CHECK(scene.states.IsEmpty());

    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.FadeOut(FrameSeconds * 8.0f).IsOk() &&
               audio.PlayState() == AudioPlayState::FadingOut && audio.SetPaused(true).IsOk() &&
               audio.SetPaused(false).IsOk();
    }));
    CHECK(
        scene.Took({AudioPlayState::FadingOut, AudioPlayState::Paused, AudioPlayState::FadingOut}));
    CHECK(scene.finished == 0);
    REQUIRE(scene.fixture.Frames(EndFrames));
    CHECK(scene.Took({AudioPlayState::Stopped}));
    CHECK(scene.finished == 1);

    // 재생이 없으면 할 일이 없고, 범위 밖은 거절한다.
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.FadeOut(1.0f).IsOk() && audio.AdjustVolume(1.0f, 0.5f).IsOk() &&
               audio.FadeOut(-1.0f).Error() == ErrorCode::InvalidArgument &&
               audio.FadeIn(1.0f, -1.0f).Error() == ErrorCode::InvalidArgument &&
               audio.AdjustVolume(1.0f, -1.0f).Error() == ErrorCode::InvalidArgument;
    }));
    CHECK(scene.states.IsEmpty());
}

// 0으로 내리는 AdjustVolume도 FadingOut을 거쳐 끝난다.
TEST(EngineAudioWorld_ComponentPlayStateAdjustToZero) {
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.loop).IsOk() && audio.Play().IsOk();
    }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.AdjustVolume(FrameSeconds * 4.0f, 0.0f).IsOk();
    }));
    REQUIRE(scene.fixture.Frames(EndFrames));
    CHECK(
        scene.Took({AudioPlayState::Playing, AudioPlayState::FadingOut, AudioPlayState::Stopped}));
    CHECK(scene.finished == 1);
}

// Stop은 상태를 바로 바꾸고 끝 알림은 소리가 멎은 뒤 온다. 다시 재생과 소리 바꾸기로 멈춘 재생은
// 끝 알림을 내지 않는다.
TEST(EngineAudioWorld_ComponentPlayStateStopAndReplace) {
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.loop).IsOk() && audio.Play().IsOk();
    }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.On([](AudioComponent& audio) noexcept { return audio.Play().IsOk(); }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.Sound(LongFrames, true)).IsOk() && audio.IsPlaying();
    }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.finished == 0);
    CHECK(scene.Took({AudioPlayState::Playing}));

    CHECK(scene.On([](AudioComponent& audio) noexcept {
        audio.Stop();
        return audio.PlayState() == AudioPlayState::Stopped;
    }));
    CHECK(scene.Took({AudioPlayState::Stopped}));
    CHECK(scene.finished == 0);
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.finished == 1);
    CHECK(scene.states.IsEmpty());

    // 빈 소리로 바꾸면 멈춘다. 끝 알림은 없다.
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.Play().IsOk() && audio.SetSound(SoundSourceRef{}).IsOk();
    }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.Took({AudioPlayState::Playing, AudioPlayState::Stopped}));
    CHECK(scene.finished == 1);
}

// 동시 발음 그룹이 받지 않아 시작하지 못한 재생은 상태만 돌아오고 끝 알림이 없다.
TEST(EngineAudioWorld_ComponentPlayStateFailedStart) {
    Scene scene;
    REQUIRE(scene.ready);
    SoundConcurrencyEntry entry;
    entry.key = 1;
    entry.settings.maxCount = 1;
    entry.settings.resolutionRule = SoundConcurrencyRule::PreventNew;
    PlayOptions options;
    options.overrideConcurrency = true;
    options.concurrencyCount = 1;
    options.concurrency[0] = entry;
    REQUIRE(scene.fixture.audio->Play2D(scene.loop, Move(options)));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetConcurrency(Span<const SoundConcurrencyEntry>(&entry, 1)).IsOk() &&
               audio.Play().IsOk();
    }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.Took({AudioPlayState::Playing, AudioPlayState::Stopped}));
    CHECK(scene.finished == 0);
}

// 끝 알림 안에서 다시 재생하면 상태가 그대로라 알림이 없고, autoDestroy는 새 재생 끝에 본다.
TEST(EngineAudioWorld_ComponentPlayStateReplayInFinished) {
    Scene scene;
    REQUIRE(scene.ready);
    scene.replays = 1;
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        audio.autoDestroy = true;
        return audio.Play().IsOk();
    }));
    uint32 waited = 0;
    while (scene.finished == 0 && waited < EndFrames) {
        REQUIRE(scene.fixture.Frame());
        ++waited;
    }

    REQUIRE(scene.finished == 1);
    CHECK(scene.Alive());
    CHECK(scene.Is(AudioPlayState::Playing));
    CHECK(scene.Took({AudioPlayState::Playing}));
    REQUIRE(scene.fixture.Frames(EndFrames));
    CHECK(scene.finished == 2);
    CHECK(scene.Took({AudioPlayState::Stopped}));
    CHECK(!scene.Alive());
}

// 끝 알림 안에서 컴포넌트를 파괴해도 된다.
TEST(EngineAudioWorld_ComponentPlayStateDestroyInFinished) {
    Scene scene;
    REQUIRE(scene.ready);
    scene.destroyOnFinish = true;
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        audio.autoDestroy = true;
        return audio.Play().IsOk();
    }));
    REQUIRE(scene.fixture.Frames(EndFrames));
    CHECK(scene.finished == 1);
    CHECK(!scene.Alive());
    // 파괴한 뒤에는 상태도 알리지 않는다.
    CHECK(scene.Took({AudioPlayState::Playing}));
}

// 상태 알림 안에서 상태를 바꾸면 그 알림이 모두 간 뒤 새 상태를 알린다. 받는 함수마다 순서가 같다.
TEST(EngineAudioWorld_ComponentPlayStateChangeInNotice) {
    Scene scene;
    REQUIRE(scene.ready);
    Array<AudioPlayState> later(scene.fixture.allocator);
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.loop).IsOk() &&
               audio.playStateChanged
                   .TryAddLambda([&scene](AudioPlayState state) noexcept {
                       if (state == AudioPlayState::Playing) {
                           CHECK(scene.On([](AudioComponent& target) noexcept {
                               target.Stop();
                               return target.PlayState() == AudioPlayState::Stopped;
                           }));
                       }
                   })
                   .IsOk() &&
               audio.playStateChanged
                   .TryAddLambda(
                       [&later](AudioPlayState state) noexcept { (void)later.TryPushBack(state); })
                   .IsOk() &&
               audio.Play().IsOk();
    }));
    CHECK(scene.Took({AudioPlayState::Playing, AudioPlayState::Stopped}));
    REQUIRE(later.Size() == 2);
    CHECK(later[0] == AudioPlayState::Playing);
    CHECK(later[1] == AudioPlayState::Stopped);
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.states.IsEmpty());
    CHECK(scene.finished == 1);
}

// World가 끝나는 동안에는 알리지 않는다.
TEST(EngineAudioWorld_ComponentPlayStateQuietAtWorldEnd) {
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.loop).IsOk() && audio.Play().IsOk();
    }));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.Took({AudioPlayState::Playing}));
    REQUIRE(scene.fixture.engine.DestroyWorld(scene.world));
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.states.IsEmpty());
    CHECK(scene.finished == 0);
}

// 가상이 되고 돌아올 때 알린다. 가상이어도 상태는 Playing이다.
TEST(EngineAudioWorld_ComponentVirtualizationChanged) {
    Scene scene;
    REQUIRE(scene.ready);
    constexpr double FarAway = 50000.0;
    auto* audioWorld = scene.world->GetSubsystem<AudioWorldSubsystem>();
    REQUIRE(audioWorld != nullptr);
    SoundAttenuation attenuation;
    attenuation.spatialize = false;
    attenuation.shapeExtents.x = 400.0f;
    CHECK(scene.On([&](AudioComponent& audio) noexcept {
        return audio.SetSound(scene.Sound(LongFrames, true, attenuation)).IsOk() &&
               audio.Play().IsOk();
    }));
    audioWorld->SetListener(Vec3d(), Quatd::Identity());
    REQUIRE(scene.fixture.Frames(SettleFrames));
    CHECK(scene.virtualStates.IsEmpty());
    audioWorld->SetListener(Vec3d(FarAway, 0.0, 0.0), Quatd::Identity());
    REQUIRE(scene.fixture.Frames(SettleFrames));
    REQUIRE(scene.virtualStates.Size() == 1);
    CHECK(scene.virtualStates[0]);
    CHECK(scene.On([](AudioComponent& audio) noexcept {
        return audio.IsVirtualized() && audio.PlayState() == AudioPlayState::Playing;
    }));
    audioWorld->SetListener(Vec3d(), Quatd::Identity());
    REQUIRE(scene.fixture.Frames(SettleFrames));
    REQUIRE(scene.virtualStates.Size() == 2);
    CHECK(!scene.virtualStates[1]);
    CHECK(scene.On([](AudioComponent& audio) noexcept { return !audio.IsVirtualized(); }));
}

} // namespace rocks::engine_audio_test::audio_component_play_state_tests_file
