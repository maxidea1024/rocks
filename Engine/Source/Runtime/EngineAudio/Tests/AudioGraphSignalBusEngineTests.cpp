#include "AudioEngineTestSupport.h"

#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f7d SoundGraph 신호 버스 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 재생 스냅숏의 버스
// 표로 patcher가 버스 칸·링·믹서 patch를 잡는다 — 재생 send → 그래프 Read → 출력(원 재생과 같은
// 크기, 정상 상태에서 부족 없음), 그래프 Write → 신호 버스 follower 값(버림 없음), 재생이 끝나면
// patch·버스 칸을 놓고 링은 믹서 블록 뒤 놓는다.
using namespace rocks;
namespace audio_graph_signal_bus_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr uint64 GraphBusKey = 0x4752425553000001ull;
constexpr uint64 GraphFollowerKey = 0x4752425553000002ull;
constexpr float SourceLevel = 0.25f;
constexpr float LevelTolerance = 0.02f;
constexpr float FollowerFloor = 0.5f;
constexpr uint32 SettleFrames = 8;
constexpr uint32 SteadyFrames = 16;
// 놓은 링이 믹서 블록 뒤 놓일 만큼의 프레임이다.
constexpr uint32 RetireFrames = 4;
constexpr uint32 SourceFrames = TestRate;

SignalBusTarget Target() noexcept {
    return SignalBusTarget{GraphBusKey, 1};
}

SoundNodeSettings BusSettings() noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = 1;
    settings.ints[1] = 0;
    return settings;
}

// 버스 칸 하나(Target)의 그래프 사운드다. reader면 Read → mono 출력, 아니면 오실레이터 →
// 출력·Write.
SoundSourceRef GraphSound(Allocator& allocator, bool reader) noexcept {
    SoundGraphBuilder builder(allocator);
    bool ok = builder.AddSignalBusSlot().IsOk() &&
              builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk();
    if (reader) {
        auto read = builder.AddNode("Sound.SignalBusRead", BusSettings());
        ok = ok && read && builder.ConnectOutput(0, read.Value(), 0).IsOk();
    } else {
        auto oscillator = builder.AddNode("Sound.Oscillator", {});
        auto write = builder.AddNode("Sound.SignalBusWrite", BusSettings());
        ok = ok && oscillator && write &&
             builder.Connect(oscillator.Value(), 0, write.Value(), 0).IsOk() &&
             builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    }

    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    auto buses = SharedPtr<SoundGeneratorSignalBuses>::TryMake(allocator);
    if (!factory || !buses) {
        return SoundSourceRef{};
    }

    buses.Value()->count = 1;
    buses.Value()->buses[0] = Target();
    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.looping = true;
    playable.generatorSignalBuses = SharedPtr<const SoundGeneratorSignalBuses>(Move(buses.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

PlayOptions SendOptions() noexcept {
    PlayOptions options;
    options.signalBusSendCount = 1;
    options.signalBusSends[0] =
        PlaySignalBusSend{Target(), audio::AudioSignalStage::PostEffect, 1.0f};
    return options;
}

ControlModulatorRef Follower(Allocator& allocator) noexcept {
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    ControlModulatorData& data = *made.Value();
    data.key = GraphFollowerKey;
    data.serial = NextControlModulationSerial();
    data.kind = ControlModulatorKind::EnvelopeFollower;
    data.follower.bus = Target();
    return ControlModulatorRef(Move(made.Value()));
}

} // namespace

// 재생 send → 그래프 Read: 그래프 출력이 원 재생과 같은 크기로 더해진다(2배). 정상 상태에서 Read
// 링은 모자라지 않는다. 둘을 멈추면 patch·버스 칸이 빠진다.
TEST(EngineAudio_SoundGraphSignalBusRead) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto source = fixture.audio->Play2D(
        MakeSound(fixture.allocator, MakeConstantPcm(fixture.allocator, SourceLevel, SourceFrames),
                  true),
        SendOptions());
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    const float direct = Peak(fixture);
    CHECK(direct > LevelTolerance);

    const SoundSourceRef sound = GraphSound(fixture.allocator, true);
    REQUIRE(sound.IsValid());
    auto graph = fixture.audio->Play2D(sound);
    REQUIRE(graph);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().graphBusPatches == 1);
    CHECK(math::Abs(Peak(fixture) - 2.0f * direct) < LevelTolerance);
    // 그래프의 읽기 노드도 버스를 읽는 쪽으로 센다.
    fixture.audio->RequestBusMetering(true);
    REQUIRE(fixture.Frames(2));
    REQUIRE(fixture.audio->SignalBusMeters().Size() == 1);
    CHECK(fixture.audio->SignalBusMeters()[0].readers == 1);
    fixture.audio->RequestBusMetering(false);
    const uint64 underruns = fixture.audio->ControlStats().graphBusUnderruns;
    REQUIRE(fixture.Frames(SteadyFrames));
    CHECK(fixture.audio->ControlStats().graphBusUnderruns == underruns);
    CHECK(math::Abs(Peak(fixture) - 2.0f * direct) < LevelTolerance);

    REQUIRE(fixture.audio->Stop(graph.Value(), 0));
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(RetireFrames));
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.graphBusPatches == 0);
    CHECK(stats.signalBuses == 0);
    CHECK(stats.graphBusRejected == 0);
}

// 그래프 Write → 신호 버스: 버스 follower가 그래프 신호를 따라 오른다. 정상 상태에서 Write 링은
// 버리지 않는다.
TEST(EngineAudio_SoundGraphSignalBusWrite) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ControlModulatorRef follower = Follower(fixture.allocator);
    REQUIRE(follower);
    REQUIRE(fixture.audio->RetainControlModulator(follower));
    REQUIRE(fixture.Frames(2));
    const Optional<float> before = fixture.audio->ControlValue(GraphFollowerKey);
    REQUIRE(before);
    CHECK(before.Value() < LevelTolerance);

    const SoundSourceRef sound = GraphSound(fixture.allocator, false);
    REQUIRE(sound.IsValid());
    auto graph = fixture.audio->Play2D(sound);
    REQUIRE(graph);
    REQUIRE(fixture.Frames(SettleFrames + SteadyFrames));
    const Optional<float> risen = fixture.audio->ControlValue(GraphFollowerKey);
    REQUIRE(risen);
    CHECK(risen.Value() > FollowerFloor);
    CHECK(fixture.audio->ControlStats().graphBusDropped == 0);
    // 쓰는 노드는 세지 않는다(follower 하나뿐이다).
    fixture.audio->RequestBusMetering(true);
    REQUIRE(fixture.Frames(2));
    REQUIRE(fixture.audio->SignalBusMeters().Size() == 1);
    CHECK(fixture.audio->SignalBusMeters()[0].readers == 1);

    REQUIRE(fixture.audio->Stop(graph.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(RetireFrames));
    CHECK(fixture.audio->ControlStats().graphBusPatches == 0);
}

} // namespace audio_graph_signal_bus_engine_tests_file
