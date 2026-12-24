#include "AudioEngineTestSupport.h"

#include <Core/Containers/Array.h>
#include <EngineAudio/AudioBeatClock.h>
#include <Platform/Clock.h>
#include <TestSupport/Test.h>

// AU10a2 엔진 박자 시계 시험이다(Docs/Design/AudioSystem 3.52.3·3.52.4절): Inline 제어 + Manual
// 렌더
// + Null Manual로 시계를 만들어 시작하고, 다음 bar Notify가 Queued → AboutToStart → Started를 경계
// frame(Queued의 일정 기준 frame + bar)으로 전달하는지, 상태 조회·이름 찾기·오류 규칙, scene 해제가
// 콜백을 그 자리에서 끊고 시계를 지우는지, 메트로놈 beat 이벤트가 순서대로 오는지, 오디오 출력 없는
// 실행이 NotReady인지 본다. tempo는 tick당 100 frame(bar 3200 frame)이라 몇 프레임 안에 경계가
// 온다.
using namespace rocks;
namespace audio_beat_clock_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr double FramesPerTick = 100.0;
constexpr uint64 BarFrames = 32 * 100;
constexpr uint64 BeatFrames = 8 * 100;

BeatClockSettings FastSettings(StringView name = {}) noexcept {
    BeatClockSettings settings;
    settings.name = name;
    settings.tempo = audio::BeatTempo::Frames(FramesPerTick);
    return settings;
}

audio::BeatBoundary NextBar() noexcept {
    audio::BeatBoundary boundary;
    boundary.quantization = audio::BeatQuantization::Bar;
    boundary.fireOnClockStart = false;
    return boundary;
}

struct CommandLog {
    explicit CommandLog(Allocator& allocator) noexcept : events(allocator) {
    }

    BeatCommandCallback Callback(Allocator& allocator) noexcept {
        auto made = BeatCommandCallback::TryCreate(
            allocator,
            [this](const BeatCommandEvent& event) noexcept { (void)events.TryPushBack(event); });
        return made ? Move(made.Value()) : BeatCommandCallback{};
    }

    bool Find(BeatCommandEventKind kind, uint64& frame) const noexcept {
        for (const BeatCommandEvent& event : events) {
            if (event.kind == kind) {
                frame = event.mixFrame;
                return true;
            }
        }

        return false;
    }

    Array<BeatCommandEvent> events;
};

} // namespace

TEST(EngineAudio_BeatClockNotifyAtBar) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
    REQUIRE(clock);
    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    CommandLog log(fixture.allocator);
    auto notify =
        fixture.audio->NotifyAtBeat(clock.Value(), NextBar(), log.Callback(fixture.allocator));
    REQUIRE(notify && notify.Value().IsValid());
    uint64 started = 0;
    for (uint32 frame = 0;
         frame < MaxTestFrames && !log.Find(BeatCommandEventKind::Started, started); ++frame) {
        REQUIRE(fixture.Frame());
    }

    uint64 queued = 0;
    uint64 about = 0;
    REQUIRE(log.Find(BeatCommandEventKind::Queued, queued));
    REQUIRE(log.Find(BeatCommandEventKind::AboutToStart, about));
    REQUIRE(log.Find(BeatCommandEventKind::Started, started));
    CHECK(about == queued + BarFrames && started == queued + BarFrames);
    CHECK(log.events[0].kind == BeatCommandEventKind::Queued);
    CHECK(log.events[log.events.Size() - 1].kind == BeatCommandEventKind::Started);

    auto info = fixture.audio->BeatClockInfoOf(clock.Value());
    REQUIRE(info);
    CHECK(info.Value().state == BeatClockRunState::Running);
    CHECK(info.Value().framesPerTick == FramesPerTick);
    CHECK(info.Value().renderTransport.bars >= 2);
    auto bar = fixture.audio->BeatDurationSeconds(clock.Value(), audio::BeatQuantization::Bar);
    REQUIRE(bar);
    CHECK(bar.Value() > 0.066 && bar.Value() < 0.067); // 3200 / 48000
    auto phase = fixture.audio->BeatPhase(clock.Value(), audio::BeatQuantization::Beat);
    REQUIRE(phase);
    CHECK(phase.Value() >= 0.0f && phase.Value() < 1.0f);
}

// 앱이 뒤로 간 동안에는 소리가 멈추므로 박자 위상도 멈춘다.
TEST(EngineAudio_BeatPhaseStopsInBackground) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
    REQUIRE(clock);
    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    bool running = false;
    for (uint32 frame = 0; frame < MaxTestFrames && !running; ++frame) {
        REQUIRE(fixture.Frame());
        auto info = fixture.audio->BeatClockInfoOf(clock.Value());
        running = info && info.Value().state == BeatClockRunState::Running;
    }

    REQUIRE(running);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredBackground);
    const auto phase = [&fixture, &clock]() noexcept {
        auto read = fixture.audio->BeatPhase(clock.Value(), audio::BeatQuantization::Beat);
        return read ? read.Value() : -1.0f;
    };
    const float first = phase();
    CHECK(first >= 0.0f);
    // 위상이 시계를 따라가면 두 값이 다르다.
    constexpr uint64 OneMillisecond = 1000000;
    const uint64 start = platform::MonotonicNanoseconds();
    while (platform::MonotonicNanoseconds() - start < OneMillisecond) {
    }

    CHECK(phase() == first);
    fixture.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredForeground);
    CHECK(phase() >= 0.0f);
}

// 이름 찾기·같은 이름 AlreadyExists, 오류 규칙(무효 id InvalidArgument, 낡은 id 명령은 무시·조회는
// NotFound, multiplier·mask 검증).
TEST(EngineAudio_BeatClockNamesAndErrors) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto music = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings("music"));
    REQUIRE(music);
    CHECK(fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings("music")).Error() ==
          ErrorCode::AlreadyExists);
    auto found = fixture.audio->FindBeatClock(AudioSceneId{}, "music");
    CHECK(found && found.Value() == music.Value());
    CHECK(fixture.audio->FindBeatClock(AudioSceneId{}, "drums").Error() == ErrorCode::NotFound);

    CHECK(fixture.audio->StartBeatClock(BeatClockId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->BeatClockInfoOf(BeatClockId{}).Error() == ErrorCode::InvalidArgument);
    audio::BeatBoundary huge = NextBar();
    huge.multiplier = audio::MaxBeatMultiplier * 2.0f;
    CHECK(fixture.audio->NotifyAtBeat(music.Value(), huge, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.audio->SubscribeBeatClock(music.Value(), 0, {}, {}).Error() ==
          ErrorCode::InvalidArgument);
    BeatClockSettings slow = FastSettings();
    slow.tempo = audio::BeatTempo::Bpm(0.0);
    CHECK(fixture.audio->CreateBeatClock(AudioSceneId{}, slow).Error() ==
          ErrorCode::InvalidArgument);

    REQUIRE(fixture.audio->DestroyBeatClock(music.Value()));
    REQUIRE(fixture.Frame());
    // 낡은 id: 명령은 아무 일도 하지 않고(성공), 조회는 NotFound.
    CHECK(fixture.audio->StartBeatClock(music.Value()));
    auto stale = fixture.audio->NotifyAtBeat(music.Value(), NextBar(), {});
    CHECK(stale && !stale.Value().IsValid());
    CHECK(fixture.audio->BeatClockInfoOf(music.Value()).Error() == ErrorCode::NotFound);
    CHECK(fixture.audio->FindBeatClock(AudioSceneId{}, "music").Error() == ErrorCode::NotFound);
}

// scene 해제는 그 scene 시계를 지우고 대기 명령 콜백을 그 자리에서 끊는다(엔진 소유 시계는 남는다).
TEST(EngineAudio_BeatClockSceneRemoval) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    REQUIRE(scene.IsValid());
    auto owned = fixture.audio->CreateBeatClock(scene, FastSettings("level"));
    auto engineClock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings("level"));
    REQUIRE(owned && engineClock);
    REQUIRE(fixture.audio->StartBeatClock(owned.Value()));
    CommandLog log(fixture.allocator);
    REQUIRE(fixture.audio->NotifyAtBeat(owned.Value(), NextBar(), log.Callback(fixture.allocator)));
    REQUIRE(fixture.Frame());
    const usize before = log.events.Size();
    fixture.audio->UnregisterScene(scene);
    REQUIRE(fixture.Frames(MaxTestFrames / 4));
    CHECK(log.events.Size() == before);
    CHECK(fixture.audio->BeatClockInfoOf(owned.Value()).Error() == ErrorCode::NotFound);
    CHECK(fixture.audio->FindBeatClock(scene, "level").Error() == ErrorCode::NotFound);
    CHECK(fixture.audio->BeatClockInfoOf(engineClock.Value()));
}

// 메트로놈: beat마다 경계 frame이 늘어나고 bar·beat 번호가 이어진다.
TEST(EngineAudio_BeatClockMetronome) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings());
    REQUIRE(clock);
    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    Array<BeatMetronomeEvent> ticks(fixture.allocator);
    auto callback = BeatMetronomeCallback::TryCreate(
        fixture.allocator,
        [&ticks](const BeatMetronomeEvent& event) noexcept { (void)ticks.TryPushBack(event); });
    REQUIRE(callback);
    auto subscription = fixture.audio->SubscribeBeatClock(
        clock.Value(), 1u << static_cast<uint32>(audio::BeatQuantization::Beat), {},
        Move(callback.Value()));
    REQUIRE(subscription && subscription.Value().IsValid());
    REQUIRE(fixture.Frames(MaxTestFrames / 4));
    REQUIRE(ticks.Size() >= 4);
    for (usize index = 1; index < ticks.Size(); ++index) {
        CHECK(!ticks[index].revoked);
        CHECK(ticks[index].mixFrame == ticks[index - 1].mixFrame + BeatFrames);
        const uint32 previous =
            (ticks[index - 1].transport.bars - 1) * 4 + ticks[index - 1].transport.beat;
        CHECK((ticks[index].transport.bars - 1) * 4 + ticks[index].transport.beat == previous + 1);
    }

    CHECK(ticks[0].transport.bars == 1 && ticks[0].transport.beat == 1);
    fixture.audio->UnsubscribeBeatClock(subscription.Value());
    const usize count = ticks.Size();
    REQUIRE(fixture.Frames(4));
    CHECK(ticks.Size() == count);
}

// 오디오 출력이 없는 실행(서버·도구)은 mix clock이 없어 NotReady다.
TEST(EngineAudio_BeatClockWithoutOutput) {
    AudioEngine fixture(DeterministicOptions(false));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->CreateBeatClock(AudioSceneId{}, FastSettings()).Error() ==
          ErrorCode::NotReady);
}

} // namespace audio_beat_clock_engine_tests_file
