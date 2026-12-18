#include "AudioEngineTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AU7e3 재생별 일시정지 시험이다(Docs/Design/AudioSystem 3.58.4절): API 입력, 소리·시계 동결과
// 이어짐, UI 재생도 멈춤, scene pause와 겹침, startPaused, 멈춘 채 Stop, 컴포넌트 값 유지,
// 통계·진단. Inline 제어 + Manual 렌더로 프레임·Pump만으로 순서를 만든다. 출력은 mono 상수 0.2의
// Direct(0.5배) = 0.1 기준이다.
namespace rocks::engine_audio_test::audio_playback_pause_tests_file {

namespace {

constexpr uint32 StartFrames = 6;
constexpr float DirectLevel = 0.1f;
constexpr uint32 OneSecond = TestRate;
// 일시정지 전환이 출력에 닿기까지의 프레임 수다(묶음 반영 → 믹서 fade 64 frame — 한 프레임 안).
constexpr uint32 SettleFrames = 2;

bool Near(float actual, float expected, float tolerance = 1.0e-4f) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

uint32 CountFor(const EventLog& log, PlaybackHandle handle, PlaybackEventKind kind) noexcept {
    uint32 count = 0;
    for (const PlaybackEvent& event : log.events) {
        count += event.handle == handle && event.kind == kind ? 1u : 0u;
    }

    return count;
}

PlaybackEndReason EndOf(const EventLog& log, PlaybackHandle handle) noexcept {
    for (const PlaybackEvent& event : log.events) {
        if (event.handle == handle && event.kind == PlaybackEventKind::Ended) {
            return event.reason;
        }
    }

    return PlaybackEndReason::None;
}

PlaybackHandle PlayIn(AudioEngine& fixture, EventLog& log, AudioSceneId scene,
                      const SoundSourceRef& sound, PlayOptions options = {}) noexcept {
    options.onEvent = log.Callback(fixture.allocator);
    auto played = fixture.audio->Play2DInScene(scene, sound, Move(options));
    return played ? played.Value() : PlaybackHandle{};
}

bool Contains(StringView text, StringView part) noexcept {
    return text.Find(part, StringComparison::CaseSensitive) != IndexNone;
}

struct WorldScope {
    explicit WorldScope(AudioEngine& fixture) noexcept {
        subsystems[0] = AudioWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "AudioPlaybackPauseTest";
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.kind = WorldKind::Game;
        desc.beginPlay = true;
        auto created = fixture.engine.CreateWorld(desc);
        world = created ? created.Value() : nullptr;
        audio = world != nullptr ? world->GetSubsystem<AudioWorldSubsystem>() : nullptr;
    }

    WorldSubsystemType subsystems[1];
    World* world = nullptr;
    AudioWorldSubsystem* audio = nullptr;
};

} // namespace

// 무효 handle은 InvalidArgument, 낡은 handle·다른 World handle은 할 일 없이 성공이다. 요청 값은
// IsPlaybackPaused로 보이고 scene pause는 들어가지 않는다.
TEST(EngineAudio_PlaybackPauseInputs) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    WorldScope scope(fixture);
    WorldScope other(fixture);
    REQUIRE(scope.audio != nullptr && other.audio != nullptr);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    auto played = scope.audio->Play2D(MakeSound(fixture.allocator, pcm, true));
    REQUIRE(played);
    const PlaybackHandle handle = played.Value();
    REQUIRE(fixture.Frames(StartFrames));

    CHECK(fixture.audio->SetPlaybackPaused(PlaybackHandle{}, true).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scope.audio->SetPlaybackPaused(PlaybackHandle{}, true).Error() ==
          ErrorCode::InvalidArgument);
    // 다른 World의 handle은 건드리지 않는다.
    REQUIRE(other.audio->SetPlaybackPaused(handle, true));
    CHECK(!other.audio->IsPlaybackPaused(handle));
    CHECK(!scope.audio->IsPlaybackPaused(handle));

    // scene pause는 요청 값에 들어가지 않는다.
    REQUIRE(scope.audio->SetPaused(true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(!scope.audio->IsPlaybackPaused(handle));
    CHECK(fixture.audio->ControlStats().pausedPlaybacks == 1);
    CHECK(fixture.audio->ControlStats().manualPausedPlaybacks == 0);
    REQUIRE(scope.audio->SetPaused(false));

    // 같은 값 반복은 결과가 같다.
    REQUIRE(scope.audio->SetPlaybackPaused(handle, true));
    REQUIRE(scope.audio->SetPlaybackPaused(handle, true));
    CHECK(scope.audio->IsPlaybackPaused(handle));
    CHECK(fixture.audio->IsPlaybackPaused(handle));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Peak(fixture) == 0.0f);
    CHECK(fixture.audio->ControlStats().manualPausedPlaybacks == 1);

    REQUIRE(scope.audio->Stop(handle, 0));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->Status(handle) == PlaybackStatus::Finished);
    CHECK(!scope.audio->IsPlaybackPaused(handle));
    // 낡은 handle은 할 일 없이 성공이다.
    CHECK(scope.audio->SetPlaybackPaused(handle, false));
    CHECK(fixture.audio->SetPlaybackPaused(handle, false));
    CHECK(fixture.audio->ControlStats().manualPausedPlaybacks == 0);
}

// 멈추면 64 frame fade 뒤 무음이고 풀면 이어진다. UI 재생도 멈춘다(scene pause와 다르다).
TEST(EngineAudio_PlaybackPausePausesUiPlayback) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    EventLog log(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    const SoundSourceRef loop = MakeSound(fixture.allocator, pcm, true);
    PlayOptions ui;
    ui.isUiSound = true;
    const PlaybackHandle uiHandle = PlayIn(fixture, log, scene, loop, Move(ui));
    const PlaybackHandle gameHandle = PlayIn(fixture, log, scene, loop);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel * 2.0f));

    REQUIRE(fixture.audio->SetPlaybackPaused(uiHandle, true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    CHECK(fixture.audio->Device()->Mixer().CountersSnapshot().pausedVoices == 1);

    REQUIRE(fixture.audio->SetPlaybackPaused(gameHandle, true));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Peak(fixture) == 0.0f);
    CHECK(fixture.audio->ControlStats().pausedPlaybacks == 2);
    CHECK(fixture.audio->ControlStats().manualPausedPlaybacks == 2);

    REQUIRE(fixture.audio->SetPlaybackPaused(uiHandle, false));
    REQUIRE(fixture.audio->SetPlaybackPaused(gameHandle, false));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), DirectLevel * 2.0f));
    CHECK(fixture.audio->ControlStats().pausedPlaybacks == 0);
    CHECK(fixture.audio->Device()->Mixer().CountersSnapshot().pausedVoices == 0);
    CHECK(CountFor(log, gameHandle, PlaybackEventKind::Started) == 1);
}

// 원인이 겹치면 둘 다 풀려야 이어진다(scene → 재생별, 재생별 → scene 두 순서).
TEST(EngineAudio_PlaybackPauseOverlapsScenePause) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    EventLog log(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    const PlaybackHandle handle =
        PlayIn(fixture, log, scene, MakeSound(fixture.allocator, pcm, true));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel));

    for (bool sceneFirst : {true, false}) {
        if (sceneFirst) {
            REQUIRE(fixture.audio->SetScenePaused(scene, true));
            REQUIRE(fixture.Frames(SettleFrames));
            REQUIRE(fixture.audio->SetPlaybackPaused(handle, true));
        } else {
            REQUIRE(fixture.audio->SetPlaybackPaused(handle, true));
            REQUIRE(fixture.Frames(SettleFrames));
            REQUIRE(fixture.audio->SetScenePaused(scene, true));
        }

        REQUIRE(fixture.Frames(SettleFrames));
        CHECK(Peak(fixture) == 0.0f);
        // 먼저 건 원인을 풀어도 다른 원인이 남아 멈춰 있다.
        if (sceneFirst) {
            REQUIRE(fixture.audio->SetScenePaused(scene, false));
        } else {
            REQUIRE(fixture.audio->SetPlaybackPaused(handle, false));
        }

        REQUIRE(fixture.Frames(SettleFrames));
        CHECK(Peak(fixture) == 0.0f);
        CHECK(fixture.audio->ControlStats().pausedPlaybacks == 1);
        if (sceneFirst) {
            REQUIRE(fixture.audio->SetPlaybackPaused(handle, false));
        } else {
            REQUIRE(fixture.audio->SetScenePaused(scene, false));
        }

        REQUIRE(fixture.Frames(SettleFrames));
        CHECK(Near(Peak(fixture), DirectLevel));
        CHECK(fixture.audio->ControlStats().pausedPlaybacks == 0);
    }
}

// startPaused와 같은 묶음 Play + SetPlaybackPaused는 Started 없이 무음으로 기다리다 풀리면
// 시작한다. 멈춘 채 Stop하면 소리 없이(정지 fade 동안에도) Started 없이 끝난다.
TEST(EngineAudio_PlaybackPauseStartAndStop) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    EventLog log(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    const SoundSourceRef loop = MakeSound(fixture.allocator, pcm, true);
    PlayOptions paused;
    paused.startPaused = true;
    const PlaybackHandle waiting = PlayIn(fixture, log, scene, loop, Move(paused));
    CHECK(fixture.audio->IsPlaybackPaused(waiting));
    const PlaybackHandle sameBatch = PlayIn(fixture, log, scene, loop);
    REQUIRE(fixture.audio->SetPlaybackPaused(sameBatch, true));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Peak(fixture) == 0.0f);
    CHECK(CountFor(log, waiting, PlaybackEventKind::Started) == 0);
    CHECK(CountFor(log, sameBatch, PlaybackEventKind::Started) == 0);
    CHECK(fixture.audio->ControlStats().pausedPlaybacks == 2);

    REQUIRE(fixture.audio->Stop(sameBatch));
    for (uint32 frame = 0; frame < StartFrames; ++frame) {
        CHECK(Peak(fixture) == 0.0f);
    }

    CHECK(EndOf(log, sameBatch) == PlaybackEndReason::Stopped);
    CHECK(CountFor(log, sameBatch, PlaybackEventKind::Started) == 0);

    REQUIRE(fixture.audio->SetPlaybackPaused(waiting, false));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(CountFor(log, waiting, PlaybackEventKind::Started) == 1);
    CHECK(Near(Peak(fixture), DirectLevel));

    // 시작한 재생을 멈춘 채 Stop해도 꼬리가 없다.
    REQUIRE(fixture.audio->SetPlaybackPaused(waiting, true));
    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(fixture.audio->Stop(waiting));
    for (uint32 frame = 0; frame < StartFrames; ++frame) {
        CHECK(Peak(fixture) == 0.0f);
    }

    CHECK(EndOf(log, waiting) == PlaybackEndReason::Stopped);
}

// record 시계: 사용자 fade-in이 재생별 일시정지 동안 멈췄다가 그 값에서 이어진다.
TEST(EngineAudio_PlaybackPauseFreezesFadeIn) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    EventLog log(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    PlayOptions options;
    options.fadeInFrames = OneSecond;
    const PlaybackHandle handle =
        PlayIn(fixture, log, scene, MakeSound(fixture.allocator, pcm, true), Move(options));
    REQUIRE(fixture.Frames(StartFrames * 2));
    const float before = Peak(fixture);
    CHECK(before > 0.0f && before < DirectLevel * 0.5f);

    REQUIRE(fixture.audio->SetPlaybackPaused(handle, true));
    REQUIRE(fixture.Frames(StartFrames * 4));
    REQUIRE(fixture.audio->SetPlaybackPaused(handle, false));
    REQUIRE(fixture.Frames(SettleFrames));
    // 묶음당 ramp 증가(0.1 × 512 / 48000)의 몇 배 안이다. 멈추지 않았다면 두 배쯤이다.
    const float step = DirectLevel * static_cast<float>(PumpFrames) / static_cast<float>(OneSecond);
    const float after = Peak(fixture);
    CHECK(after > before - step && after < before + step * 6.0f);
}

// 컴포넌트 값은 다음 Play에 넘어가고 Stop이 지우지 않는다. IsPlaying은 pause여도 참이다.
TEST(EngineAudioWorld_ComponentSetPaused) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    WorldScope scope(fixture);
    REQUIRE(scope.world != nullptr && scope.audio != nullptr);
    auto actor = scope.world->SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto added = scope.world->AddComponent<AudioComponent>(actor.Value());
    REQUIRE(added);
    REQUIRE(scope.world->FinishSpawning(actor.Value()));
    const ObjectHandle component = added.Value();
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    const SoundSourceRef loop = MakeSound(fixture.allocator, pcm, true);

    // 재생 없을 때는 값만 남는다.
    REQUIRE(scope.world->With<AudioComponent>(component, [&](AudioComponent& audio) noexcept {
        audio.SetSound(loop);
        return audio.SetPaused(true);
    }));
    REQUIRE(scope.world->With<AudioComponent>(
        component, [](AudioComponent& audio) noexcept { return audio.Play(); }));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Peak(fixture) == 0.0f);
    PlaybackHandle playback;
    bool playing = false;
    REQUIRE(scope.world->With<AudioComponent>(component, [&](AudioComponent& audio) noexcept {
        playback = audio.Playback();
        playing = audio.IsPlaying();
    }));
    CHECK(playing);
    CHECK(scope.audio->IsPlaybackPaused(playback));

    REQUIRE(scope.world->With<AudioComponent>(
        component, [](AudioComponent& audio) noexcept { return audio.SetPaused(false); }));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), DirectLevel));

    REQUIRE(scope.world->With<AudioComponent>(component, [](AudioComponent& audio) noexcept {
        if (auto paused = audio.SetPaused(true); !paused) {
            return paused;
        }

        audio.Stop(0);
        return audio.Play();
    }));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Peak(fixture) == 0.0f);
    bool stillPaused = false;
    REQUIRE(scope.world->With<AudioComponent>(component, [&](AudioComponent& audio) noexcept {
        stillPaused = audio.IsPaused() && scope.audio->IsPlaybackPaused(audio.Playback());
    }));
    CHECK(stillPaused);
    REQUIRE(scope.world->With<AudioComponent>(
        component, [](AudioComponent& audio) noexcept { audio.Stop(0); }));
    REQUIRE(fixture.Frames(StartFrames));
}

// audio.stats는 일시정지 수와 재생별 수를, audio.playback은 요청 값을 보인다.
TEST(EngineAudio_PlaybackPauseDiagnostics) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    EventLog log(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.2f, OneSecond);
    const PlaybackHandle handle =
        PlayIn(fixture, log, scene, MakeSound(fixture.allocator, pcm, true));
    REQUIRE(fixture.audio->SetPlaybackPaused(handle, true));
    REQUIRE(fixture.Frames(StartFrames));

    StringBuilder<> stats(fixture.allocator);
    REQUIRE(fixture.audio->DescribeStats(stats));
    CHECK(Contains(stats.View(), "audio paused playbacks=1 manual=1\n"));
    StringBuilder<> one(fixture.allocator);
    REQUIRE(fixture.audio->DescribePlayback(handle.slot, one));
    CHECK(Contains(one.View(), " paused=1\n"));
}

} // namespace rocks::engine_audio_test::audio_playback_pause_tests_file
