#include "../Private/AudioGraphTransmitter.h"
#include "AudioEngineTestSupport.h"

#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f7b SoundGraph Send·Receive 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 장치 채널 표가
// (이름, 형식)마다 채널을 참조 계수로 나누고 가득 차면 CapacityExceeded와 거절 계수, 마지막이
// 놓이면 비운다. 두 재생 사이 값이 Send → Receive로 가고 보내기 전은 Default다.
using namespace rocks;
namespace audio_graph_transmit_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr float SentLevel = 0.75f;
constexpr float ReceiveDefault = -1.0f;
constexpr uint32 TransmitSettleFrames = 8;
constexpr uint64 TransmitTestBits = 42;

SoundSourceRef GraphSound(Allocator& allocator, SoundGraphBuilder& builder) noexcept {
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!built) {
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

SoundNodeSettings TransmitSettings(uint32 address) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(SoundPinType::Float);
    settings.ints[1] = static_cast<int32>(address);
    return settings;
}

// 입력 "Level" → Send.Float "Bus", 오실레이터 → mono 출력이다.
SoundSourceRef SenderSound(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    auto address = builder.AddAddress("Bus", SoundPinType::Float);
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    auto input = builder.AddInput("Level", SoundPinType::Float, SoundValue::Float(0.0f));
    if (!address || !oscillator || !input) {
        return SoundSourceRef{};
    }

    auto send = builder.AddNode("Sound.Send", TransmitSettings(address.Value()));
    if (!send || !builder.ConnectInput(input.Value(), send.Value(), 0) ||
        !builder.SetOutputFormat(audio::ChannelLayout::Mono) ||
        !builder.ConnectOutput(0, oscillator.Value(), 0)) {
        return SoundSourceRef{};
    }

    return GraphSound(allocator, builder);
}

// Receive.Float "Bus"(Default -1) → 값 출력 "Got", 오실레이터 → mono 출력이다.
SoundSourceRef ReceiverSound(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    auto address = builder.AddAddress("Bus", SoundPinType::Float);
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    auto got = builder.AddValueOutput("Got", SoundPinType::Float);
    if (!address || !oscillator || !got) {
        return SoundSourceRef{};
    }

    auto receive = builder.AddNode("Sound.Receive", TransmitSettings(address.Value()));
    if (!receive || !builder.SetDefault(receive.Value(), 0, SoundValue::Float(ReceiveDefault)) ||
        !builder.ConnectValueOutput(got.Value(), receive.Value(), 0) ||
        !builder.SetOutputFormat(audio::ChannelLayout::Mono) ||
        !builder.ConnectOutput(0, oscillator.Value(), 0)) {
        return SoundSourceRef{};
    }

    return GraphSound(allocator, builder);
}

float Got(AudioEngine& fixture, GraphOutputWatch watch) noexcept {
    auto reading = fixture.audio->GraphOutputWatchValue(watch);
    return reading && reading.Value().hasValue ? reading.Value().value.floatValue : 0.0f;
}

} // namespace

// 채널 표: 같은 (이름, 형식)은 같은 채널이고 형식이 다르면 다른 채널, 가득 차면 CapacityExceeded와
// Rejected, 마지막이 놓이면 비워 다시 쓴다.
TEST(EngineAudio_GraphTransmitTable) {
    SystemAllocator allocator;
    GraphTransmitTable table(allocator);
    REQUIRE(table.Initialize());
    auto first = table.Acquire("Bus", SoundPinType::Float);
    auto again = table.Acquire("Bus", SoundPinType::Float);
    auto other = table.Acquire("Bus", SoundPinType::Int);
    REQUIRE(first);
    REQUIRE(again);
    REQUIRE(other);
    CHECK(first.Value() == again.Value());
    CHECK(first.Value() != other.Value());
    first.Value()->bits = TransmitTestBits;
    first.Value()->sequence = 1;

    // 하나를 놓아도 다른 사용자가 있으면 값이 남는다. 마지막이 놓이면 비운다.
    table.Release(again.Value());
    CHECK(first.Value()->bits == TransmitTestBits);
    table.Release(first.Value());
    auto reused = table.Acquire("Bus", SoundPinType::Float);
    REQUIRE(reused);
    CHECK(reused.Value()->sequence == 0);
    CHECK(reused.Value()->bits == 0);

    // 남은 칸을 모두 채우면 다음은 CapacityExceeded다.
    char name[8] = {};
    for (uint32 index = 2; index < MaxGraphTransmitChannels; ++index) {
        name[0] = static_cast<char>('A' + index % 26);
        name[1] = static_cast<char>('A' + index / 26 % 26);
        name[2] = static_cast<char>('A' + index / (26 * 26));
        REQUIRE(table.Acquire(StringView(name, 3), SoundPinType::Bool));
    }

    CHECK(table.Rejected() == 0);
    CHECK(table.Acquire("Overflow", SoundPinType::Float).Error() == ErrorCode::CapacityExceeded);
    CHECK(table.Rejected() == 1);
}

// 두 재생: 보내기 전 Receive는 Default, 보낸 뒤 Send 입력 값이다(보낸 재생이 끝나도 값은 남는다).
TEST(EngineAudio_SoundGraphSendReceive) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sender = SenderSound(fixture.allocator);
    const SoundSourceRef receiver = ReceiverSound(fixture.allocator);
    REQUIRE(sender.IsValid());
    REQUIRE(receiver.IsValid());
    const PlaybackHandle receiving = fixture.audio->Play2D(receiver).Value();
    auto got = fixture.audio->WatchGraphOutput(receiving, "Got");
    REQUIRE(got);
    REQUIRE(fixture.Frames(TransmitSettleFrames));
    CHECK(Got(fixture, got.Value()) == ReceiveDefault);

    const PlaybackHandle sending = fixture.audio->Play2D(sender).Value();
    REQUIRE(fixture.audio->SetFloatParameter(sending, "Level", SentLevel));
    REQUIRE(fixture.Frames(TransmitSettleFrames));
    CHECK(Got(fixture, got.Value()) == SentLevel);

    REQUIRE(fixture.audio->Stop(sending, 0));
    REQUIRE(fixture.Frames(TransmitSettleFrames));
    CHECK(Got(fixture, got.Value()) == SentLevel);
    CHECK(fixture.audio->ControlStats().graphTransmitRejected == 0);
    REQUIRE(fixture.audio->Stop(receiving, 0));
    REQUIRE(fixture.RunUntilIdle());
}

} // namespace audio_graph_transmit_engine_tests_file
