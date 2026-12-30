#include "AudioEngineTestSupport.h"

#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f7a1b SoundGraph 출력 감시 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 값 출력의 마지막
// 값·trigger 수를 프레임마다 받고, 교체는 같은 이름·형식으로 다시 잇고(사라진 출력은 active 거짓),
// 재생이 끝나면 active 거짓, 놓은 감시는 InvalidArgument다.
using namespace rocks;
namespace audio_graph_watch_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr float WatchLevel = 0.25f;
constexpr float ReplacedLevel = 2.0f;
constexpr int32 WatchRepeats = 3;
constexpr uint32 WatchSettleFrames = 8;

// 오실레이터 → mono 출력이고 값 출력 둘이다: "Level"(Float — 입력 Level + 0)과 "Beat"(Trigger —
// OnPlay부터 64 frame 간격 세 번). replaced면 "Level"이 상수 1 + 1이고 "Beat"가 없다.
SoundSourceRef WatchGraphSound(Allocator& allocator, bool replaced) noexcept {
    SoundGraphBuilder builder(allocator);
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    auto add = builder.AddNode("Sound.Add.Float", {});
    auto level = builder.AddValueOutput("Level", SoundPinType::Float);
    if (!oscillator || !add || !level) {
        return SoundSourceRef{};
    }

    bool ok = builder.ConnectValueOutput(level.Value(), add.Value(), 0).IsOk() &&
              builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
              builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    if (replaced) {
        ok = ok && builder.SetDefault(add.Value(), 0, SoundValue::Float(1.0f)).IsOk() &&
             builder.SetDefault(add.Value(), 1, SoundValue::Float(1.0f)).IsOk();
    } else {
        constexpr double PeriodSeconds = 64.0 / static_cast<double>(TestRate);
        auto input = builder.AddInput("Level", SoundPinType::Float, SoundValue::Float(0.0f));
        auto repeat = builder.AddNode("Sound.TriggerRepeat", {});
        auto beat = builder.AddValueOutput("Beat", SoundPinType::Trigger);
        ok = ok && input && repeat && beat &&
             builder.ConnectInput(input.Value(), add.Value(), 0).IsOk() &&
             builder.ConnectInput(SoundGraphOnPlayInput, repeat.Value(), 0).IsOk() &&
             builder.SetDefault(repeat.Value(), 2, SoundValue::Time(PeriodSeconds)).IsOk() &&
             builder.SetDefault(repeat.Value(), 3, SoundValue::Int(WatchRepeats)).IsOk() &&
             builder.ConnectValueOutput(beat.Value(), repeat.Value(), 0).IsOk();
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
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

GraphOutputReading Reading(AudioEngine& fixture, GraphOutputWatch watch) noexcept {
    auto reading = fixture.audio->GraphOutputWatchValue(watch);
    return reading ? reading.Value() : GraphOutputReading{};
}

} // namespace

// 감시: 시작 전에 건 감시가 첫 블록부터 값·trigger를 받는다(trigger는 프레임마다 그 프레임 몫).
// 오류는 잘못된 handle InvalidArgument, 없는 이름 NotFound, 잘못된 watch InvalidArgument다.
TEST(EngineAudio_SoundGraphOutputWatch) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = WatchGraphSound(fixture.allocator, false);
    REQUIRE(sound.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", WatchLevel));
    auto level = fixture.audio->WatchGraphOutput(handle, "Level");
    auto beat = fixture.audio->WatchGraphOutput(handle, "Beat");
    REQUIRE(level);
    REQUIRE(beat);
    CHECK(fixture.audio->WatchGraphOutput(handle, "Missing").Error() == ErrorCode::NotFound);
    CHECK(fixture.audio->WatchGraphOutput(PlaybackHandle{}, "Level").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.audio->GraphOutputWatchValue(GraphOutputWatch{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!Reading(fixture, level.Value()).hasValue);

    uint32 triggers = 0;
    for (uint32 frame = 0; frame < WatchSettleFrames; ++frame) {
        REQUIRE(fixture.Frames(1));
        triggers += Reading(fixture, beat.Value()).triggers;
    }

    const GraphOutputReading first = Reading(fixture, level.Value());
    CHECK(first.hasValue);
    CHECK(first.active);
    CHECK(first.value.type == SoundPinType::Float);
    CHECK(first.value.floatValue == WatchLevel);
    CHECK(triggers == static_cast<uint32>(WatchRepeats));
    CHECK(Reading(fixture, beat.Value()).hasValue);

    // 놓은 감시는 InvalidArgument다(다시 놓아도 아무 일 없음).
    auto extra = fixture.audio->WatchGraphOutput(handle, "Level");
    REQUIRE(extra);
    fixture.audio->UnwatchGraphOutput(extra.Value());
    fixture.audio->UnwatchGraphOutput(extra.Value());
    CHECK(fixture.audio->GraphOutputWatchValue(extra.Value()).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 교체는 같은 이름·형식(Level)을 새 그래프 출력으로 다시 잇고 사라진 출력(Beat)은 active 거짓이다.
// 재생이 끝나면 남은 감시도 active 거짓이고 마지막 값은 남는다.
TEST(EngineAudio_SoundGraphOutputWatchReplace) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = WatchGraphSound(fixture.allocator, false);
    const SoundSourceRef replaced = WatchGraphSound(fixture.allocator, true);
    REQUIRE(sound.IsValid());
    REQUIRE(replaced.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", WatchLevel));
    auto level = fixture.audio->WatchGraphOutput(handle, "Level");
    auto beat = fixture.audio->WatchGraphOutput(handle, "Beat");
    REQUIRE(level);
    REQUIRE(beat);
    REQUIRE(fixture.Frames(WatchSettleFrames));
    CHECK(Reading(fixture, level.Value()).value.floatValue == WatchLevel);

    REQUIRE(fixture.audio->ReplaceGraph(handle, replaced, 0.0f));
    REQUIRE(fixture.Frames(WatchSettleFrames));
    const GraphOutputReading after = Reading(fixture, level.Value());
    CHECK(after.active);
    CHECK(after.value.floatValue == ReplacedLevel);
    CHECK(!Reading(fixture, beat.Value()).active);
    // 교체 뒤 그래프에 없는 이름은 NotFound다.
    CHECK(fixture.audio->WatchGraphOutput(handle, "Beat").Error() == ErrorCode::NotFound);

    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(1));
    const GraphOutputReading ended = Reading(fixture, level.Value());
    CHECK(!ended.active);
    CHECK(ended.value.floatValue == ReplacedLevel);
}

} // namespace audio_graph_watch_engine_tests_file
