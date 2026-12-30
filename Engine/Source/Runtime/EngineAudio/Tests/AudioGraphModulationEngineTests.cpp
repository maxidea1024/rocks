#include "AudioEngineTestSupport.h"

#include <Audio/ControlModulationMath.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f7c SoundGraph 모듈레이션 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 재생 스냅숏의
// 모듈레이터 표로 ModulationSystem 칸을 잡아 묶음마다 그래프 칸에 쓴다 — 버스 기본값, 전역 버스 값,
// Volume 매개변수의 단위 값, Mix 곱, 재생이 끝나면 칸을 놓는다.
using namespace rocks;
namespace audio_graph_modulation_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr float FirstBusValue = 0.25f;
constexpr float SecondBusValue = 0.5f;
constexpr uint32 ModulationSettleFrames = 8;
constexpr uint64 FirstBusKey = 0x4752414d4f440001ull;
constexpr uint64 SecondBusKey = 0x4752414d4f440002ull;
constexpr float Tolerance = 1e-5f;

ControlModulatorRef Bus(Allocator& allocator, uint64 key,
                        const audio::ControlParameterValues& parameter) noexcept {
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return ControlModulatorRef{};
    }

    made.Value()->key = key;
    made.Value()->serial = NextControlModulationSerial();
    made.Value()->kind = ControlModulatorKind::Bus;
    made.Value()->parameter = parameter;
    return ControlModulatorRef(Move(made.Value()));
}

bool Output(SoundGraphBuilder& builder, StringView runtimeId, const SoundNodeSettings& settings,
            StringView name, bool normalized) noexcept {
    auto node = builder.AddNode(runtimeId, settings);
    auto out = builder.AddValueOutput(name, SoundPinType::Float);
    return node && out &&
           builder.SetDefault(node.Value(), 0, SoundValue::Bool(normalized)).IsOk() &&
           builder.ConnectValueOutput(out.Value(), node.Value(), 0).IsOk();
}

// 모듈레이터 칸 둘: 0 → "Value"(정규)·"Unit"(단위), Mix(0, 1) → "Product"다.
SoundSourceRef GraphSound(Allocator& allocator, const ControlModulatorRef& first,
                          const ControlModulatorRef& second) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings value;
    value.ints[0] = 0;
    SoundNodeSettings mix;
    mix.ints[0] = 0;
    mix.ints[1] = 1;
    mix.ints[2] = -1;
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    const bool ok = builder.AddModulatorSlot().IsOk() && builder.AddModulatorSlot().IsOk() &&
                    oscillator && Output(builder, "Sound.ModulatorValue", value, "Value", true) &&
                    Output(builder, "Sound.ModulatorValue", value, "Unit", false) &&
                    Output(builder, "Sound.MixModulators", mix, "Product", true) &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    auto modulation = SharedPtr<SoundGeneratorModulation>::TryMake(allocator);
    if (!factory || !modulation) {
        return SoundSourceRef{};
    }

    modulation.Value()->modulatorCount = 2;
    modulation.Value()->modulators[0] = first;
    modulation.Value()->modulators[1] = second;
    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.generatorModulation =
        SharedPtr<const SoundGeneratorModulation>(Move(modulation.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

float Read(AudioEngine& fixture, GraphOutputWatch watch) noexcept {
    auto reading = fixture.audio->GraphOutputWatchValue(watch);
    return reading && reading.Value().hasValue ? reading.Value().value.floatValue : -1.0f;
}

} // namespace

// 버스 기본값(1) → 전역 버스 값, Volume 매개변수의 단위 값, 두 버스 곱. 재생이 끝나면 칸을 놓는다.
TEST(EngineAudio_SoundGraphModulators) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const audio::ControlParameterValues volume =
        audio::DefaultControlParameter(audio::ControlParameterKind::Volume);
    const ControlModulatorRef first = Bus(fixture.allocator, FirstBusKey, volume);
    const ControlModulatorRef second =
        Bus(fixture.allocator, SecondBusKey,
            audio::DefaultControlParameter(audio::ControlParameterKind::Linear));
    REQUIRE(first);
    REQUIRE(second);
    const SoundSourceRef sound = GraphSound(fixture.allocator, first, second);
    REQUIRE(sound.IsValid());
    const PlaybackHandle playing = fixture.audio->Play2D(sound).Value();
    auto value = fixture.audio->WatchGraphOutput(playing, "Value");
    auto unit = fixture.audio->WatchGraphOutput(playing, "Unit");
    auto product = fixture.audio->WatchGraphOutput(playing, "Product");
    REQUIRE(value);
    REQUIRE(unit);
    REQUIRE(product);
    REQUIRE(fixture.Frames(ModulationSettleFrames));
    CHECK(math::Abs(Read(fixture, value.Value()) - 1.0f) < Tolerance);

    REQUIRE(fixture.audio->SetGlobalControlBusValue(first, FirstBusValue, 0.0f));
    REQUIRE(fixture.audio->SetGlobalControlBusValue(second, SecondBusValue, 0.0f));
    REQUIRE(fixture.Frames(ModulationSettleFrames));
    CHECK(math::Abs(Read(fixture, value.Value()) - FirstBusValue) < Tolerance);
    CHECK(math::Abs(Read(fixture, unit.Value()) -
                    audio::ControlNormalizedToUnit(volume, FirstBusValue)) < Tolerance);
    CHECK(math::Abs(Read(fixture, product.Value()) - FirstBusValue * SecondBusValue) < Tolerance);

    REQUIRE(fixture.audio->Stop(playing, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.audio->ClearAllGlobalControlBusValues(0.0f));
    REQUIRE(fixture.Frames(ModulationSettleFrames));
    CHECK(fixture.audio->ControlStats().controlModulators == 0);
}

} // namespace audio_graph_modulation_engine_tests_file
