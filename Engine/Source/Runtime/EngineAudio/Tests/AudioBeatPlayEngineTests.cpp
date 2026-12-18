#include "AudioEngineTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioBeatClock.h>
#include <TestSupport/Test.h>

// AU10a3 박자 재생 시험이다(Docs/Design/AudioSystem 3.52.4절): Inline 제어 + Manual 렌더 + Null
// Manual로 시계 경계에 맞춘 재생이 기한까지 voice를 잡지 않고(BeatPending), 재생 Started의
// mixFrame이 경계 frame(박자 명령 Queued의 일정 기준 frame + bar)인지, 대기 중 Stop·시계
// 정지(cancel)가 재생을 끝내고 박자 명령을 Canceled로 끝내는지, scene 일시정지 중 확정이
// Rescheduled(Paused)인지, 낡은 시계 NotFound, 진단 줄을 본다. tempo는 tick당 100 frame(bar 3200
// frame)이다.
using namespace rocks;
namespace audio_beat_play_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint64 BarFrames = 32 * 100;
// 출력 캡처 길이(frame — 경계 시작 뒤까지)다.
constexpr uint32 CaptureFrames = 64 * PumpFrames;
// 늦은 확정 시험이 묶음 사이에 몰아 도는 렌더 frame(bar 둘)이다.
constexpr uint32 LatePumpFrames = static_cast<uint32>(2 * BarFrames);
// 원본 길이(loop — 시험 동안 끝나지 않게)다.
constexpr uint32 SourceFrames = TestRate;

BeatClockSettings FastSettings() noexcept {
    BeatClockSettings settings;
    settings.tempo = audio::BeatTempo::Frames(100.0);
    return settings;
}

audio::BeatBoundary NextBar() noexcept {
    audio::BeatBoundary boundary;
    boundary.quantization = audio::BeatQuantization::Bar;
    boundary.fireOnClockStart = false;
    return boundary;
}

struct BeatLog {
    explicit BeatLog(Allocator& allocator) noexcept : events(allocator) {
    }

    BeatCommandCallback Callback(Allocator& allocator) noexcept {
        auto made = BeatCommandCallback::TryCreate(
            allocator,
            [this](const BeatCommandEvent& event) noexcept { (void)events.TryPushBack(event); });
        return made ? Move(made.Value()) : BeatCommandCallback{};
    }

    bool Find(BeatCommandEventKind kind, uint64& frame,
              BeatRescheduleReason* reason = nullptr) const noexcept {
        for (const BeatCommandEvent& event : events) {
            if (event.kind == kind) {
                frame = event.mixFrame;
                if (reason != nullptr) {
                    *reason = event.reason;
                }

                return true;
            }
        }

        return false;
    }

    Array<BeatCommandEvent> events;
};

struct Played {
    PlaybackHandle handle;
    BeatClockId clock;
};

Played StartBeatPlay(AudioEngine& fixture, EventLog& playbackLog, BeatLog& beatLog,
                     const SharedPtr<const SoundPcm>& pcm, bool startClock = true) noexcept {
    Played played;
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
    if (!clock) {
        return played;
    }

    played.clock = clock.Value();
    if (startClock) {
        (void)fixture.audio->StartBeatClock(played.clock);
    }

    PlayOptions options;
    options.onEvent = playbackLog.Callback(fixture.allocator);
    BeatPlay beat;
    beat.clock = played.clock;
    beat.boundary = NextBar();
    beat.onBeat = beatLog.Callback(fixture.allocator);
    options.beat = Move(beat);
    auto handle = fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true), Move(options));
    played.handle = handle ? handle.Value() : PlaybackHandle{};
    return played;
}

uint64 StartedFrame(const EventLog& log) noexcept {
    for (const PlaybackEvent& event : log.events) {
        if (event.kind == PlaybackEventKind::Started) {
            return event.mixFrame;
        }
    }

    return audio::UnsetMixFrame;
}

PlaybackEndReason EndReason(const EventLog& log) noexcept {
    for (const PlaybackEvent& event : log.events) {
        if (event.kind == PlaybackEventKind::Ended) {
            return event.reason;
        }
    }

    return PlaybackEndReason::None;
}

} // namespace

// 경계 재생: 기한까지 voice 없음(beatPendingPlays 1, activeVoices 0), 재생 Started는 경계
// frame이다.
TEST(EngineAudio_BeatPlayStartsAtBoundary) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    EventLog playbackLog(fixture.allocator);
    BeatLog beatLog(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    const Played played = StartBeatPlay(fixture, playbackLog, beatLog, pcm);
    REQUIRE(played.handle.IsValid());
    REQUIRE(fixture.Frame());
    AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.beatPendingPlays == 1 && stats.activeVoices == 0);
    CHECK(stats.beatClocks == 1 && stats.beatCommandsPending == 1);
    for (uint32 frame = 0;
         frame < MaxTestFrames && StartedFrame(playbackLog) == audio::UnsetMixFrame; ++frame) {
        REQUIRE(fixture.Frame());
    }

    uint64 queued = 0;
    REQUIRE(beatLog.Find(BeatCommandEventKind::Queued, queued));
    CHECK(StartedFrame(playbackLog) == queued + BarFrames);
    uint64 about = 0;
    CHECK(beatLog.Find(BeatCommandEventKind::AboutToStart, about) && about == queued + BarFrames);
    stats = fixture.audio->ControlStats();
    CHECK(stats.beatPendingPlays == 0 && stats.activeVoices == 1);

    StringBuilder<> text(fixture.allocator);
    REQUIRE(fixture.audio->DescribeStats(text));
    CHECK(text.View().Find(StringView("audio beat clocks=1"), StringComparison::CaseSensitive) !=
          IndexNone);
    StringBuilder<> clocks(fixture.allocator);
    REQUIRE(fixture.audio->DescribeBeatClocks(clocks));
    CHECK(clocks.View().Find(StringView("state=running"), StringComparison::CaseSensitive) !=
          IndexNone);
}

// 대기 중 Stop은 재생을 Ended(Stopped)로 끝내고 박자 명령은 Canceled다(voice를 잡은 적이 없다).
TEST(EngineAudio_BeatPlayStopWhilePending) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    EventLog playbackLog(fixture.allocator);
    BeatLog beatLog(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    const Played played = StartBeatPlay(fixture, playbackLog, beatLog, pcm);
    REQUIRE(played.handle.IsValid());
    REQUIRE(fixture.Frame());
    REQUIRE(fixture.audio->Stop(played.handle));
    REQUIRE(fixture.Frames(3));
    uint64 frame = 0;
    CHECK(EndReason(playbackLog) == PlaybackEndReason::Stopped);
    CHECK(StartedFrame(playbackLog) == audio::UnsetMixFrame);
    CHECK(beatLog.Find(BeatCommandEventKind::Canceled, frame));
    CHECK(fixture.audio->ControlStats().beatCommandsPending == 0);
}

// 시계 정지(cancel)는 대기 재생을 Ended(Stopped)로 끝낸다.
TEST(EngineAudio_BeatPlayClockStopCancels) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    EventLog playbackLog(fixture.allocator);
    BeatLog beatLog(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    const Played played = StartBeatPlay(fixture, playbackLog, beatLog, pcm);
    REQUIRE(played.handle.IsValid());
    REQUIRE(fixture.Frame());
    REQUIRE(fixture.audio->StopBeatClock(played.clock, true));
    REQUIRE(fixture.Frames(3));
    uint64 frame = 0;
    CHECK(EndReason(playbackLog) == PlaybackEndReason::Stopped);
    CHECK(beatLog.Find(BeatCommandEventKind::Canceled, frame));
}

// 일시정지된 scene의 비 UI 박자 재생은 확정 때 Rescheduled(Paused)로 미뤄진다(runWhilePaused 시계).
TEST(EngineAudio_BeatPlayPausedSceneReschedules) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    REQUIRE(scene.IsValid());
    BeatClockSettings settings = FastSettings();
    settings.runWhilePaused = true;
    auto clock = fixture.audio->CreateBeatClock(scene, settings);
    REQUIRE(clock);
    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    REQUIRE(fixture.audio->SetScenePaused(scene, true));
    BeatLog beatLog(fixture.allocator);
    PlayOptions options;
    BeatPlay beat;
    beat.clock = clock.Value();
    beat.boundary = NextBar();
    beat.onBeat = beatLog.Callback(fixture.allocator);
    options.beat = Move(beat);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    REQUIRE(fixture.audio->Play2DInScene(scene, MakeSound(fixture.allocator, pcm, true),
                                         Move(options)));
    uint64 frame = 0;
    BeatRescheduleReason reason = BeatRescheduleReason::None;
    for (uint32 step = 0;
         step < MaxTestFrames && !beatLog.Find(BeatCommandEventKind::Rescheduled, frame, &reason);
         ++step) {
        REQUIRE(fixture.Frame());
    }

    CHECK(beatLog.Find(BeatCommandEventKind::Rescheduled, frame, &reason));
    CHECK(reason == BeatRescheduleReason::Paused);
    CHECK(fixture.audio->ControlStats().beatReschedules >= 1);
}

// 재생별로 멈춘(startPaused) 박자 재생도 scene이 돌아가는 채 확정 때 Rescheduled(Paused)로
// 미뤄지고, 풀면 그 뒤 경계에서 시작한다(3.58.2절).
TEST(EngineAudio_BeatPlayManualPauseReschedules) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
    REQUIRE(clock);
    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    EventLog playbackLog(fixture.allocator);
    BeatLog beatLog(fixture.allocator);
    PlayOptions options;
    options.startPaused = true;
    options.onEvent = playbackLog.Callback(fixture.allocator);
    BeatPlay beat;
    beat.clock = clock.Value();
    beat.boundary = NextBar();
    beat.onBeat = beatLog.Callback(fixture.allocator);
    options.beat = Move(beat);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    auto played = fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true), Move(options));
    REQUIRE(played);
    uint64 rescheduled = 0;
    BeatRescheduleReason reason = BeatRescheduleReason::None;
    for (uint32 step = 0; step < MaxTestFrames &&
                          !beatLog.Find(BeatCommandEventKind::Rescheduled, rescheduled, &reason);
         ++step) {
        REQUIRE(fixture.Frame());
    }

    CHECK(beatLog.Find(BeatCommandEventKind::Rescheduled, rescheduled, &reason));
    CHECK(reason == BeatRescheduleReason::Paused);
    CHECK(StartedFrame(playbackLog) == audio::UnsetMixFrame);

    REQUIRE(fixture.audio->SetPlaybackPaused(played.Value(), false));
    for (uint32 step = 0; step < MaxTestFrames && StartedFrame(playbackLog) == audio::UnsetMixFrame;
         ++step) {
        REQUIRE(fixture.Frame());
    }

    uint64 queued = 0;
    REQUIRE(beatLog.Find(BeatCommandEventKind::Queued, queued));
    const uint64 started = StartedFrame(playbackLog);
    REQUIRE(started != audio::UnsetMixFrame);
    // Rescheduled의 frame은 새 기한이다. 그 전에 풀었으면 그 기한에, 늦었으면 뒤 경계에 시작한다.
    CHECK(started >= rescheduled);
    CHECK((started - queued) % BarFrames == 0);
}

// 낡은 시계로는 재생하지 않는다(NotFound), 무효 시계는 InvalidArgument.
TEST(EngineAudio_BeatPlayStaleClock) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
    REQUIRE(clock);
    REQUIRE(fixture.audio->DestroyBeatClock(clock.Value()));
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    PlayOptions stale;
    BeatPlay beat;
    beat.clock = clock.Value();
    beat.boundary = NextBar();
    stale.beat = Move(beat);
    CHECK(fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true), Move(stale)).Error() ==
          ErrorCode::NotFound);
    PlayOptions invalid;
    invalid.beat = BeatPlay{};
    CHECK(fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true), Move(invalid)).Error() ==
          ErrorCode::InvalidArgument);
}

// 출력 정밀도: 캡처한 출력의 첫 비영 표본 frame이 재생 Started의 mixFrame(= 경계 frame)이다.
TEST(EngineAudio_BeatPlayOutputStartsAtBoundary) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    Array<float> capture(fixture.allocator);
    REQUIRE(capture.TryResize(static_cast<usize>(CaptureFrames) * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(capture.Data(), capture.Size()));
    EventLog playbackLog(fixture.allocator);
    BeatLog beatLog(fixture.allocator);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
    const Played played = StartBeatPlay(fixture, playbackLog, beatLog, pcm);
    REQUIRE(played.handle.IsValid());
    for (uint32 frame = 0;
         frame < MaxTestFrames && StartedFrame(playbackLog) == audio::UnsetMixFrame; ++frame) {
        REQUIRE(fixture.Frame());
    }

    REQUIRE(fixture.Frames(2));
    const uint64 started = StartedFrame(playbackLog);
    REQUIRE(started != audio::UnsetMixFrame && started < CaptureFrames);
    uint64 first = audio::UnsetMixFrame;
    for (usize index = 0; index < capture.Size(); ++index) {
        if (capture[index] != 0.0f) {
            first = index / 2;
            break;
        }
    }

    CHECK(first == started);
}

// 늦은 확정: 묶음 사이에 렌더가 기한을 넘기면 StartWhenReady 박자 재생은 다음 경계로 미룬다
// (Rescheduled Late). SkipToNow는 늦은 확정 frame에 바로 시작한다(박자 Started가 기한 뒤).
TEST(EngineAudio_BeatPlayLateCommit) {
    for (const PlayNotReadyPolicy policy :
         {PlayNotReadyPolicy::StartWhenReady, PlayNotReadyPolicy::SkipToNow}) {
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        // 묶음 간격 기록을 짧게 채운다(확정 여유가 기한보다 작게).
        REQUIRE(fixture.Frames(4));
        auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
        REQUIRE(clock);
        REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
        EventLog playbackLog(fixture.allocator);
        BeatLog beatLog(fixture.allocator);
        PlayOptions options;
        options.onEvent = playbackLog.Callback(fixture.allocator);
        options.notReady = policy;
        BeatPlay beat;
        beat.clock = clock.Value();
        beat.boundary = NextBar();
        beat.onBeat = beatLog.Callback(fixture.allocator);
        options.beat = Move(beat);
        const SharedPtr<const SoundPcm> pcm =
            MakeConstantPcm(fixture.allocator, 0.25f, SourceFrames);
        REQUIRE(fixture.audio->Play2D(MakeSound(fixture.allocator, pcm, true), Move(options)));
        // 묶음 하나 뒤 렌더를 bar 둘만큼 몰아 돈다(다음 묶음의 일정 기준 frame이 기한 뒤).
        REQUIRE(fixture.Frame(LatePumpFrames));
        uint64 seen = 0;
        for (uint32 step = 0;
             step < MaxTestFrames && !beatLog.Find(BeatCommandEventKind::Rescheduled, seen) &&
             !beatLog.Find(BeatCommandEventKind::Started, seen);
             ++step) {
            REQUIRE(fixture.Frame());
        }

        uint64 queued = 0;
        REQUIRE(beatLog.Find(BeatCommandEventKind::Queued, queued));
        uint64 frame = 0;
        if (policy == PlayNotReadyPolicy::StartWhenReady) {
            BeatRescheduleReason reason = BeatRescheduleReason::None;
            REQUIRE(beatLog.Find(BeatCommandEventKind::Rescheduled, frame, &reason));
            CHECK(reason == BeatRescheduleReason::Late);
            CHECK(frame > queued + BarFrames && (frame - queued) % BarFrames == 0);
            CHECK(StartedFrame(playbackLog) == audio::UnsetMixFrame);
        } else {
            CHECK(!beatLog.Find(BeatCommandEventKind::Rescheduled, frame));
            REQUIRE(beatLog.Find(BeatCommandEventKind::Started, frame));
            CHECK(frame > queued + BarFrames);
            for (uint32 step = 0;
                 step < MaxTestFrames && StartedFrame(playbackLog) == audio::UnsetMixFrame;
                 ++step) {
                REQUIRE(fixture.Frame());
            }

            CHECK(StartedFrame(playbackLog) == frame);
        }
    }
}

} // namespace audio_beat_play_engine_tests_file
