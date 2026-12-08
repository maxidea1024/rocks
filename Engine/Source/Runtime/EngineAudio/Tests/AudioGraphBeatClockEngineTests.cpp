#include "AudioEngineTestSupport.h"

#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f7e SoundGraph BeatClock 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 재생 scene의 이름
// 붙은 박자 시계를 그래프가 찾아 믹스 frame 기준 Beat·Bar trigger와 transport 값을 낸다. 시계가
// 멈춰 있으면 trigger 없음·값 0, 없는 이름도 같다.
using namespace rocks;
namespace audio_graph_beat_clock_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

// 240 BPM이면 beat 12000 frame, 4/4 bar 48000 frame이다(48 kHz).
constexpr double ClockBpm = 240.0;
constexpr StringView ClockName = "Main";
constexpr uint32 IdleFrames = 4;
// 시작 명령부터 센다 — 시작 경계(transport 0)와 12000·24000·36000·48000의 beat 다섯, 0·48000의
// bar 둘이 든다(100 × 512 = 51200 frame — 명령 적용·감시 회신 지연 몇 프레임을 빼도 48000을 넘고
// 60000에는 못 미친다).
constexpr uint32 CountFrames = 100;
constexpr uint32 CountedBeats = 5;
constexpr uint32 CountedBars = 2;

// BeatClock(name) → 값 출력 "OnBeat"·"OnBar"(Trigger)·"Beat"·"Bar"(Int), 오실레이터 → mono
// 출력이다.
SoundSourceRef ClockGraphSound(Allocator& allocator, StringView name) noexcept {
    SoundGraphBuilder builder(allocator);
    auto clock = builder.AddBeatClock(name);
    SoundNodeSettings settings;
    settings.ints[0] = clock ? static_cast<int32>(clock.Value()) : -1;
    auto node = builder.AddNode("Sound.BeatClock", settings);
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    bool ok = clock && node && oscillator &&
              builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
              builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    constexpr StringView Names[] = {"OnBeat", "OnBar", "Beat", "Bar"};
    constexpr SoundPinType Types[] = {SoundPinType::Trigger, SoundPinType::Trigger,
                                      SoundPinType::Int, SoundPinType::Int};
    for (uint32 output = 0; output < 4 && ok; ++output) {
        auto added = builder.AddValueOutput(Names[output], Types[output]);
        ok = added && builder.ConnectValueOutput(added.Value(), node.Value(), output).IsOk();
    }

    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.looping = true;
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

GraphOutputReading Reading(AudioEngine& fixture, GraphOutputWatch watch) noexcept {
    auto reading = fixture.audio->GraphOutputWatchValue(watch);
    return reading ? reading.Value() : GraphOutputReading{};
}

struct ClockWatches {
    GraphOutputWatch onBeat;
    GraphOutputWatch onBar;
    GraphOutputWatch beat;
    GraphOutputWatch bar;
};

bool Watch(AudioEngine& fixture, PlaybackHandle handle, ClockWatches& watches) noexcept {
    auto onBeat = fixture.audio->WatchGraphOutput(handle, "OnBeat");
    auto onBar = fixture.audio->WatchGraphOutput(handle, "OnBar");
    auto beat = fixture.audio->WatchGraphOutput(handle, "Beat");
    auto bar = fixture.audio->WatchGraphOutput(handle, "Bar");
    if (!onBeat || !onBar || !beat || !bar) {
        return false;
    }

    watches = ClockWatches{onBeat.Value(), onBar.Value(), beat.Value(), bar.Value()};
    return true;
}

struct Counted {
    uint32 beats = 0;
    uint32 bars = 0;
    bool ok = true;
};

Counted Count(AudioEngine& fixture, const ClockWatches& watches, uint32 frames) noexcept {
    Counted counted;
    for (uint32 frame = 0; frame < frames && counted.ok; ++frame) {
        counted.ok = fixture.Frames(1);
        counted.beats += Reading(fixture, watches.onBeat).triggers;
        counted.bars += Reading(fixture, watches.onBar).triggers;
    }

    return counted;
}

BeatClockSettings Settings() noexcept {
    BeatClockSettings settings;
    settings.name = ClockName;
    settings.tempo = audio::BeatTempo::Bpm(ClockBpm);
    return settings;
}

} // namespace

// 멈춘 시계는 trigger 없음·값 0이다. 시작하면 beat마다 OnBeat, bar마다 OnBar가 오고, Beat·Bar 값은
// 마지막 블록 시작의 transport다.
TEST(EngineAudio_SoundGraphBeatClock) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, Settings());
    REQUIRE(clock);
    const SoundSourceRef sound = ClockGraphSound(fixture.allocator, ClockName);
    REQUIRE(sound.IsValid());
    auto handle = fixture.audio->Play2D(sound);
    REQUIRE(handle);
    ClockWatches watches;
    REQUIRE(Watch(fixture, handle.Value(), watches));
    const Counted idle = Count(fixture, watches, IdleFrames);
    REQUIRE(idle.ok);
    CHECK(idle.beats == 0);
    CHECK(idle.bars == 0);
    CHECK(Reading(fixture, watches.beat).hasValue);
    CHECK(Reading(fixture, watches.beat).value.intValue == 0);

    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    const Counted running = Count(fixture, watches, CountFrames);
    REQUIRE(running.ok);
    CHECK(running.beats == CountedBeats);
    CHECK(running.bars == CountedBars);
    CHECK(Reading(fixture, watches.bar).value.intValue == 2);
    CHECK(Reading(fixture, watches.beat).value.intValue == 1);
    CHECK(fixture.audio->ControlStats().beatClocks == 1);

    REQUIRE(fixture.audio->Stop(handle.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 재생 scene에 없는 이름의 시계는 무음 시계다(재생은 된다).
TEST(EngineAudio_SoundGraphBeatClockMissing) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto clock = fixture.audio->CreateBeatClock(AudioSceneId{}, Settings());
    REQUIRE(clock);
    REQUIRE(fixture.audio->StartBeatClock(clock.Value()));
    const SoundSourceRef sound = ClockGraphSound(fixture.allocator, "Other");
    REQUIRE(sound.IsValid());
    auto handle = fixture.audio->Play2D(sound);
    REQUIRE(handle);
    ClockWatches watches;
    REQUIRE(Watch(fixture, handle.Value(), watches));
    const Counted counted = Count(fixture, watches, IdleFrames);
    REQUIRE(counted.ok);
    CHECK(counted.beats == 0);
    CHECK(Reading(fixture, watches.bar).value.intValue == 0);
    REQUIRE(fixture.audio->Stop(handle.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
}

} // namespace audio_graph_beat_clock_engine_tests_file
