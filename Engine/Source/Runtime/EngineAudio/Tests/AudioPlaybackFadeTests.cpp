#include "AudioEngineTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU11c 재생 페이드와 알림 시험이다(Docs/Design/AudioSystem 3.63.8절 1–5): 곡선, 지금 크기에서
// 잇기, 끝내는 페이드와 가장 이른 끝, 일시정지, voice 없는 재생, 박자 재생, 가상 전환 알림. Inline
// 제어 + Manual 렌더로 프레임만으로 순서를 만든다. 출력은 mono 상수 0.2의 Direct(0.5배) = 0.1
// 기준이고, 아래 Level은 그 기준으로 나눈 페이더 크기다.
namespace rocks::engine_audio_test::audio_playback_fade_tests_file {

namespace {

constexpr float SourceLevel = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr uint32 SourceFrames = TestRate;
constexpr float FrameSeconds = static_cast<float>(PumpFrames) / static_cast<float>(TestRate);
// 명령이 소리로 나오기까지의 프레임 수다.
constexpr uint32 SettleFrames = 4;
// 1초 페이드에서 렌더와 출력이 어긋나는 몇 프레임만큼의 오차다.
constexpr float RampTolerance = 0.06f;
constexpr float LevelTolerance = 5.0e-3f;
// 출력이 렌더 시각보다 늦을 수 있는 시간이다.
constexpr float OutputLag = FrameSeconds * 6.0f;

struct Rig {
    explicit Rig(const AudioEngineHostOptions& options = DeterministicOptions(true)) noexcept
        : fixture(options), log(fixture.allocator), chunk(fixture.allocator) {
        if (!fixture.initialized || !chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
            return;
        }

        const SharedPtr<const SoundPcm> pcm =
            MakeConstantPcm(fixture.allocator, SourceLevel, SourceFrames);
        loop = MakeSound(fixture.allocator, pcm, true);
        // 가까우면 줄지 않고, 멀면(4000 cm 밖) 들리지 않는 감쇠다.
        SoundAttenuation attenuation;
        attenuation.spatialize = false;
        attenuation.shapeExtents.x = 400.0f;
        farLoop = MakeSound(fixture.allocator, pcm, true, 0, 0, attenuation);
        scene = fixture.audio->RegisterScene();
        ready = loop.IsValid() && farLoop.IsValid();
    }

    PlaybackHandle Play(PlayOptions options = {}) noexcept {
        options.onEvent = log.Callback(fixture.allocator);
        auto played = fixture.audio->Play2D(loop, Move(options));
        return played ? played.Value() : PlaybackHandle{};
    }

    PlaybackHandle PlayFar() noexcept {
        PlayOptions options;
        options.onEvent = log.Callback(fixture.allocator);
        auto played =
            fixture.audio->PlayAtInScene(scene, farLoop, Vec3d(FarAway, 0.0, 0.0), Move(options));
        return played ? played.Value() : PlaybackHandle{};
    }

    void ListenFrom(double x) noexcept {
        fixture.audio->SetSceneListener(scene, Vec3d(x, 0.0, 0.0), Quatd::Identity());
    }

    // frames를 돌린 뒤의 페이더 크기다.
    float Level(uint32 frames = 0) noexcept {
        if (!fixture.Frames(frames)) {
            return -1.0f;
        }

        const float peak = CapturePeak(fixture, chunk).left;
        fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>());
        return peak / DirectLevel;
    }

    bool Finished(PlaybackHandle handle) noexcept {
        return fixture.audio->Status(handle) == PlaybackStatus::Finished;
    }

    // 끝난 이유다(끝나지 않았으면 None).
    PlaybackEndReason EndReason() const noexcept {
        for (const PlaybackEvent& event : log.events) {
            if (event.kind == PlaybackEventKind::Ended) {
                return event.reason;
            }
        }

        return PlaybackEndReason::None;
    }

    static constexpr double FarAway = 50000.0;

    AudioEngine fixture;
    EventLog log;
    Array<float> chunk;
    SoundSourceRef loop;
    SoundSourceRef farLoop;
    AudioSceneId scene;
    bool ready = false;
};

bool Near(float actual, float expected, float tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// 페이드 진행 t에서 0 → 1 곡선의 값이다(UE FVolumeFader의 식).
float CurveAt(AudioFadeCurve curve, float t) noexcept {
    constexpr float Pi = 3.14159265358979f;
    switch (curve) {
    case AudioFadeCurve::Linear:
        break;
    case AudioFadeCurve::Logarithmic:
        // −80 dB에서 0 dB까지 고르게 오른다.
        return platform::PlatformMath::Pow(10.0f, (t - 1.0f) * 80.0f / 20.0f);
    case AudioFadeCurve::SCurve:
        return 0.5f * platform::PlatformMath::Sin(Pi * t - 0.5f * Pi) + 0.5f;
    case AudioFadeCurve::Sine:
        return platform::PlatformMath::Sin(0.5f * Pi * t);
    }

    return t;
}

} // namespace

TEST(EngineAudio_PlaybackFadeInputs) {
    Rig rig;
    REQUIRE(rig.ready);
    const PlaybackHandle handle = rig.Play();
    REQUIRE(handle.IsValid());
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    const float infinity = platform::BitCast<float>(uint32{0x7f800000u});
    for (const PlayFade& broken :
         {PlayFade{-1.0f}, PlayFade{infinity}, PlayFade{1.0f, -0.1f},
          PlayFade{1.0f, audio::MaxVoiceGain * 2.0f}, PlayFade{1.0f, infinity}}) {
        CHECK(audio.AdjustPlaybackVolume(handle, broken).Error() == ErrorCode::InvalidArgument);
        CHECK(audio.FadeOutPlayback(handle, broken).Error() == ErrorCode::InvalidArgument);
        PlayOptions options;
        options.fadeIn = broken;
        CHECK(audio.Play2D(rig.loop, Move(options)).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(audio.AdjustPlaybackVolume(PlaybackHandle{}, PlayFade{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(audio.Stop(handle, 0));
    REQUIRE(rig.fixture.Frames(SettleFrames));
    REQUIRE(rig.Finished(handle));
    // 낡은 handle은 할 일 없이 성공이다.
    CHECK(audio.AdjustPlaybackVolume(handle, PlayFade{}));
    CHECK(audio.FadeOutPlayback(handle, PlayFade{}));
}

// 네 곡선이 0에서 level까지 UE 식대로 오르고, 끝에서 FadedIn이 한 번 온다.
TEST(EngineAudio_PlaybackFadeInCurves) {
    for (const AudioFadeCurve curve : {AudioFadeCurve::Linear, AudioFadeCurve::Logarithmic,
                                       AudioFadeCurve::SCurve, AudioFadeCurve::Sine}) {
        Rig rig;
        REQUIRE(rig.ready);
        PlayOptions options;
        options.fadeIn = PlayFade{1.0f, 1.0f, curve};
        REQUIRE(rig.Play(Move(options)).IsValid());
        const auto matches = [&](uint32 frames) noexcept {
            const float level = rig.Level(frames);
            const float t = static_cast<float>(rig.fixture.audio->CompletedMixFrame()) /
                            static_cast<float>(TestRate);
            // 곡선이 가파른 곳에서도 맞도록 크기가 아니라 시각의 오차로 견준다(올라가는 곡선에만
            // 맞는 식이다).
            return level >= CurveAt(curve, math::Max(t - OutputLag, 0.0f)) - LevelTolerance &&
                   level <= CurveAt(curve, t) + LevelTolerance;
        };
        CHECK(matches(1));
        // 4분의 1쯤에서는 네 곡선의 값이 서로 다르다.
        CHECK(matches(22));
        CHECK(matches(22));
        // Logarithmic은 끝에 가까워야 바닥에서 떨어진다.
        CHECK(matches(40));
        CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 0);
        CHECK(Near(rig.Level(60), 1.0f, LevelTolerance));
        CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 1);
        CHECK(rig.log.Count(PlaybackEventKind::Started) == 1);
        CHECK(rig.log.Count(PlaybackEventKind::Ended) == 0);
    }
}

// 길이가 0인 시작 페이드는 바로 level이고, 그래도 FadedIn은 온다.
TEST(EngineAudio_PlaybackFadeInZeroSeconds) {
    Rig rig;
    REQUIRE(rig.ready);
    PlayOptions options;
    options.fadeIn = PlayFade{0.0f, 0.5f};
    REQUIRE(rig.Play(Move(options)).IsValid());
    CHECK(Near(rig.Level(SettleFrames), 0.5f, LevelTolerance));
    CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 1);
}

// 지금 크기에서 잇고, 음량 배수와 따로 곱한다. 0으로 내리면 끝난다.
TEST(EngineAudio_PlaybackFadeAdjust) {
    Rig rig;
    REQUIRE(rig.ready);
    PlayOptions options;
    options.fadeIn = PlayFade{1.0f};
    const PlaybackHandle handle = rig.Play(Move(options));
    const float before = rig.Level(46);
    REQUIRE(Near(before, 0.5f, RampTolerance));
    CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 0);
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    REQUIRE(audio.AdjustPlaybackVolume(handle, PlayFade{1.0f, 0.25f}));
    // 튀지 않고 그 자리에서 내려간다. 시작 페이드는 바로 끝난 것으로 알린다.
    CHECK(Near(rig.Level(1), before, RampTolerance));
    CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 1);
    CHECK(Near(rig.Level(100), 0.25f, LevelTolerance));
    CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 1);
    REQUIRE(audio.SetParameter(handle, PlaybackParameter::Volume, 2.0f));
    CHECK(Near(rig.Level(SettleFrames), 0.5f, LevelTolerance));

    REQUIRE(audio.AdjustPlaybackVolume(handle, PlayFade{FrameSeconds * 10.0f, 0.0f}));
    REQUIRE(rig.fixture.Frames(6));
    CHECK(!rig.Finished(handle));
    REQUIRE(rig.fixture.Frames(10));
    CHECK(rig.Finished(handle));
    CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
    CHECK(rig.log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(rig.fixture.RunUntilIdle());
}

// 크기가 남아도 끝나고, 더 큰 크기는 무시하고, 더 긴 페이드나 다시 올리기는 끝을 늦추지 않는다.
TEST(EngineAudio_PlaybackFadeOutKeepsEarliestEnd) {
    const PlayFade shortFade{FrameSeconds * 16.0f, 0.5f};
    {
        Rig rig;
        REQUIRE(rig.ready);
        const PlaybackHandle handle = rig.Play();
        AudioEngineSubsystem& audio = *rig.fixture.audio;
        REQUIRE(rig.fixture.Frames(SettleFrames));
        REQUIRE(audio.FadeOutPlayback(handle, PlayFade{0.0f, 1.0f}));
        REQUIRE(rig.fixture.Frames(SettleFrames));
        CHECK(!rig.Finished(handle));

        REQUIRE(audio.FadeOutPlayback(handle, shortFade));
        CHECK(Near(rig.Level(12), 0.6f, 0.1f));
        CHECK(!rig.Finished(handle));
        // 정지 fade와 알림 전달까지 넉넉히 둔다.
        REQUIRE(rig.fixture.Frames(16));
        CHECK(rig.Finished(handle));
        CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
    }

    // 뒤이은 명령 둘 다 처음 정한 끝을 늦추지 못한다.
    for (const bool raise : {false, true}) {
        Rig rig;
        REQUIRE(rig.ready);
        const PlaybackHandle handle = rig.Play();
        AudioEngineSubsystem& audio = *rig.fixture.audio;
        REQUIRE(rig.fixture.Frames(SettleFrames));
        REQUIRE(audio.FadeOutPlayback(handle, shortFade));
        REQUIRE(rig.fixture.Frames(SettleFrames));
        if (raise) {
            REQUIRE(audio.AdjustPlaybackVolume(handle, PlayFade{0.0f, 1.0f}));
        } else {
            REQUIRE(audio.FadeOutPlayback(handle, PlayFade{10.0f, 0.0f}));
        }

        CHECK(Near(rig.Level(2), raise ? 1.0f : 0.85f, 0.1f));
        CHECK(!rig.Finished(handle));
        REQUIRE(rig.fixture.Frames(24));
        CHECK(rig.Finished(handle));
        CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
    }
}

// voice를 받았지만 보내지 못한(명령 링이 참) 재생도 끝내는 페이드를 지킨다.
TEST(EngineAudio_PlaybackFadeOutBeforeSubmit) {
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.commandCapacity = 2;
    Rig rig(options);
    REQUIRE(rig.ready);
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    PlaybackHandle last;
    for (uint32 index = 0; index < 4; ++index) {
        last = rig.Play();
        REQUIRE(last.IsValid());
    }

    // 렌더 없이 묶음만 돌려 링을 비우지 않는다.
    REQUIRE(rig.fixture.engine.RunFrame());
    REQUIRE(audio.ControlStats().pendingDeferred == 2);
    REQUIRE(audio.FadeOutPlayback(last, PlayFade{0.0f, 0.0f}));
    REQUIRE(rig.fixture.Frames(16));
    CHECK(rig.Finished(last));
    CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
    CHECK(rig.log.Count(PlaybackEventKind::Ended) == 1);
}

// 일시정지 동안 페이드와 끝 시각이 멈춘다.
TEST(EngineAudio_PlaybackFadePauses) {
    Rig rig;
    REQUIRE(rig.ready);
    const PlaybackHandle handle = rig.Play();
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    REQUIRE(rig.fixture.Frames(SettleFrames));
    REQUIRE(audio.FadeOutPlayback(handle, PlayFade{FrameSeconds * 20.0f, 0.0f}));
    REQUIRE(rig.fixture.Frames(10));
    REQUIRE(audio.SetPlaybackPaused(handle, true));
    REQUIRE(rig.fixture.Frames(60));
    CHECK(!rig.Finished(handle));
    REQUIRE(audio.SetPlaybackPaused(handle, false));
    CHECK(Near(rig.Level(2), 0.4f, 0.12f));
    CHECK(!rig.Finished(handle));
    REQUIRE(rig.fixture.Frames(22));
    CHECK(rig.Finished(handle));
    CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
}

// 확정을 기다린 시간은 시작 페이드에 들어가지 않는다.
TEST(EngineAudio_PlaybackFadeInStartsAtBeat) {
    Rig rig;
    REQUIRE(rig.ready);
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    BeatClockSettings settings;
    settings.tempo = audio::BeatTempo::Frames(100.0);
    // 페이드 둘(fadeIn, fadeInFrames) 모두 같은 자리에서 시작한다.
    for (const bool ramp : {false, true}) {
        auto clock = audio.CreateBeatClock(AudioSceneId{}, settings);
        REQUIRE(clock);
        PlayOptions options;
        if (ramp) {
            options.fadeInFrames = TestRate;
        } else {
            options.fadeIn = PlayFade{1.0f};
        }

        BeatPlay beat;
        beat.clock = clock.Value();
        beat.boundary.quantization = audio::BeatQuantization::Bar;
        beat.boundary.fireOnClockStart = false;
        options.beat = Move(beat);
        const PlaybackHandle handle = rig.Play(Move(options));
        REQUIRE(handle.IsValid());
        // 멈춘 시계를 페이드 길이보다 오래 기다린다.
        REQUIRE(rig.fixture.Frames(120));
        CHECK(audio.Status(handle) == PlaybackStatus::Pending);
        REQUIRE(audio.StartBeatClock(clock.Value()));
        uint32 waited = 0;
        while (audio.Status(handle) == PlaybackStatus::Pending && waited < MaxTestFrames) {
            REQUIRE(rig.fixture.Frame());
            ++waited;
        }

        REQUIRE(audio.Status(handle) == PlaybackStatus::Playing);
        CHECK(rig.Level() < 0.15f);
        CHECK(Near(rig.Level(110), 1.0f, LevelTolerance));
        REQUIRE(audio.Stop(handle, 0));
        REQUIRE(rig.fixture.RunUntilIdle());
    }
}

// 확정 전에 멈췄다 풀어도 확정한 시작부터 잰다. 확정 전에 바꾼 크기는 시작 페이드의 목표가 되고,
// 끝내는 페이드는 재생을 바로 끝낸다.
TEST(EngineAudio_PlaybackFadeWhileBeatPending) {
    Rig rig;
    REQUIRE(rig.ready);
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    BeatClockSettings settings;
    settings.tempo = audio::BeatTempo::Frames(100.0);
    auto clock = audio.CreateBeatClock(AudioSceneId{}, settings);
    REQUIRE(clock);
    const auto playPending = [&]() noexcept {
        PlayOptions options;
        options.fadeIn = PlayFade{1.0f};
        BeatPlay beat;
        beat.clock = clock.Value();
        beat.boundary.quantization = audio::BeatQuantization::Bar;
        beat.boundary.fireOnClockStart = false;
        options.beat = Move(beat);
        return rig.Play(Move(options));
    };

    const PlaybackHandle ended = playPending();
    REQUIRE(ended.IsValid());
    REQUIRE(rig.fixture.Frames(SettleFrames));
    REQUIRE(audio.FadeOutPlayback(ended, PlayFade{10.0f, 0.0f}));
    REQUIRE(rig.fixture.Frames(SettleFrames));
    CHECK(rig.Finished(ended));
    CHECK(rig.EndReason() == PlaybackEndReason::Stopped);

    const PlaybackHandle handle = playPending();
    REQUIRE(handle.IsValid());
    REQUIRE(rig.fixture.Frames(SettleFrames));
    REQUIRE(audio.SetPlaybackPaused(handle, true));
    REQUIRE(audio.AdjustPlaybackVolume(handle, PlayFade{0.0f, 0.5f}));
    REQUIRE(audio.StartBeatClock(clock.Value()));
    REQUIRE(rig.fixture.Frames(120));
    CHECK(audio.Status(handle) == PlaybackStatus::Pending);
    REQUIRE(audio.SetPlaybackPaused(handle, false));
    uint32 waited = 0;
    while (audio.Status(handle) == PlaybackStatus::Pending && waited < MaxTestFrames) {
        REQUIRE(rig.fixture.Frame());
        ++waited;
    }

    REQUIRE(audio.Status(handle) == PlaybackStatus::Playing);
    CHECK(rig.Level() < 0.1f);
    CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 0);
    CHECK(Near(rig.Level(50), 0.25f, RampTolerance));
    CHECK(Near(rig.Level(70), 0.5f, LevelTolerance));
    CHECK(rig.log.Count(PlaybackEventKind::FadedIn) == 1);
}

// 가상이 되고 돌아올 때 번갈아 알린다. voice 없는 가상 재생도 끝 시각에 끝난다.
TEST(EngineAudio_PlaybackFadeVirtualNotices) {
    Rig rig;
    REQUIRE(rig.ready);
    rig.ListenFrom(Rig::FarAway);
    const PlaybackHandle handle = rig.PlayFar();
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    REQUIRE(rig.fixture.Frames(SettleFrames));
    CHECK(rig.log.Count(PlaybackEventKind::Virtualized) == 0);
    for (uint32 round = 1; round <= 2; ++round) {
        rig.ListenFrom(0.0);
        REQUIRE(rig.fixture.Frames(SettleFrames));
        CHECK(rig.log.Count(PlaybackEventKind::Virtualized) == round);
        CHECK(rig.log.Count(PlaybackEventKind::Realized) == round - 1);
        rig.ListenFrom(Rig::FarAway);
        REQUIRE(rig.fixture.Frames(SettleFrames));
        CHECK(rig.log.Count(PlaybackEventKind::Virtualized) == round);
        CHECK(rig.log.Count(PlaybackEventKind::Realized) == round);
    }

    rig.ListenFrom(0.0);
    REQUIRE(rig.fixture.Frames(SettleFrames));
    REQUIRE(audio.ControlStats().virtualPlaybacks == 1);
    REQUIRE(audio.FadeOutPlayback(handle, PlayFade{FrameSeconds * 10.0f, 0.0f}));
    REQUIRE(rig.fixture.Frames(6));
    CHECK(!rig.Finished(handle));
    REQUIRE(rig.fixture.Frames(8));
    CHECK(rig.Finished(handle));
    CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
    CHECK(rig.log.events[rig.log.events.Size() - 1].kind == PlaybackEventKind::Ended);
}

// 끝내기로 한 재생은 들리지 않는 곳으로 가도 가상이 되지 않고 제시간에 끝난다.
TEST(EngineAudio_PlaybackFadeOutDoesNotVirtualize) {
    Rig rig;
    REQUIRE(rig.ready);
    rig.ListenFrom(Rig::FarAway);
    const PlaybackHandle handle = rig.PlayFar();
    AudioEngineSubsystem& audio = *rig.fixture.audio;
    REQUIRE(rig.fixture.Frames(SettleFrames));
    REQUIRE(audio.FadeOutPlayback(handle, PlayFade{FrameSeconds * 16.0f, 0.5f}));
    REQUIRE(rig.fixture.Frames(SettleFrames));
    rig.ListenFrom(0.0);
    REQUIRE(rig.fixture.Frames(8));
    CHECK(!rig.Finished(handle));
    REQUIRE(rig.fixture.Frames(18));
    CHECK(rig.Finished(handle));
    CHECK(rig.EndReason() == PlaybackEndReason::Stopped);
    CHECK(rig.log.Count(PlaybackEventKind::Virtualized) == 0);
}

} // namespace rocks::engine_audio_test::audio_playback_fade_tests_file
