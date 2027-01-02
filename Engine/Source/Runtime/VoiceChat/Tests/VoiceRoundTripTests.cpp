#include <Audio/AudioCaptureStream.h>
#include <Audio/NullAudioCapture.h>
#include <AudioOpus/OpusVoiceCodec.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <VoiceChat/Tests/VoiceTestSignal.h>
#include <VoiceChat/VoiceReceiver.h>
#include <VoiceChat/VoiceSender.h>

// 마이크에서 재생까지의 시험이다(Docs/Design/AudioSystem 3.69.9절): 실제 Opus로 묶은 소리를 잃고
// 뒤바꾸고 겹쳐 보내도 소리가 제시간에 나온다.
using namespace rocks;
namespace voice_round_trip_tests_file {

using namespace rocks::voicechat;

namespace {

constexpr uint64 Millisecond = 1'000'000;

struct Travelling {
    uint8 bytes[MaxVoicePacketBytes] = {};
    usize size = 0;
    // 도착할 20 ms의 번호다.
    uint32 due = 0;
};

// 묶음 열에 하나를 잃고, 일곱에 하나를 40 ms 늦추고, 다섯에 하나를 두 번 보낸다.
class RoughNetwork final : public VoicePacketSink {
public:
    explicit RoughNetwork(Allocator& allocator) noexcept : packets(allocator) {
    }

    void OnVoicePacket(Span<const uint8> bytes) noexcept override {
        ++sent;
        if (sent % 10 == 0) {
            ++lost;
            return;
        }

        Travelling packet;
        packet.size = bytes.Size();
        for (usize index = 0; index < bytes.Size(); ++index) {
            packet.bytes[index] = bytes[index];
        }

        packet.due = tick + (sent % 7 == 0 ? 2 : 0);
        REQUIRE(packets.TryPushBack(packet));
        if (sent % 5 == 0) {
            packet.due += 1;
            REQUIRE(packets.TryPushBack(packet));
        }
    }

    Array<Travelling> packets;
    uint32 tick = 0;
    uint32 sent = 0;
    uint32 lost = 0;
};

} // namespace

TEST(VoiceRoundTrip_SurvivesLossReorderingAndDuplicates) {
    constexpr uint32 SpokenFrames = 250;
    constexpr uint32 AllFrames = 300;
    SystemAllocator allocator;
    audio::AudioCaptureRequest request;
    request.sampleRate = VoiceSampleRate;
    request.channels = 1;
    audio::AudioCaptureOptions options;
    options.ringMilliseconds = 1000;
    auto backend = UniquePtr<audio::NullAudioCapture>::TryMake(allocator);
    REQUIRE(backend);
    audio::NullAudioCapture& microphone = *backend.Value();
    auto stream = audio::AudioCaptureStream::TryOpen(
        request, UniquePtr<audio::AudioCaptureBackend>(Move(backend.Value())), {}, options,
        allocator);
    REQUIRE(stream);
    auto reader = stream.Value()->AcquireReader(allocator);
    auto encoder = audio::CreateOpusVoiceEncoder(allocator, DefaultVoiceBitrate);
    auto decoder = audio::CreateOpusVoiceDecoder(allocator);
    REQUIRE(reader);
    REQUIRE(encoder);
    REQUIRE(decoder);
    auto sender = VoiceSender::TryCreate(allocator, Move(encoder.Value()), {}, 65400, 30);
    auto receiver = VoiceReceiver::TryCreate(allocator, Move(decoder.Value()), {});
    REQUIRE(sender);
    REQUIRE(receiver);
    receiver.Value()->BeginPlayback();
    auto generator = receiver.Value()->CreateGenerator(allocator);
    REQUIRE(generator);

    RoughNetwork network(allocator);
    sender.Value()->SetTalking(true);
    REQUIRE(sender.Value()->Update(*reader.Value(), network));
    uint32 heard = 0;
    testcodec::SpeechSignal speech;
    for (uint32 tick = 0; tick < AllFrames; ++tick) {
        network.tick = tick;
        if (tick == SpokenFrames) {
            sender.Value()->SetTalking(false);
        }

        float samples[VoiceFrameSamples];
        for (float& sample : samples) {
            sample = speech.Next();
        }

        (void)microphone.Push(samples, VoiceFrameSamples);
        REQUIRE(sender.Value()->Update(*reader.Value(), network));
        receiver.Value()->Update((1000 + tick * VoiceFrameMilliseconds) * Millisecond);
        for (usize index = 0; index < network.packets.Size();) {
            const Travelling& packet = network.packets[index];
            if (packet.due > tick) {
                ++index;
                continue;
            }

            REQUIRE(receiver.Value()->Push(Span<const uint8>(packet.bytes, packet.size),
                                           (1000 + tick * VoiceFrameMilliseconds) * Millisecond));
            REQUIRE(network.packets.TryRemoveAt(index));
        }

        float out[VoiceFrameSamples];
        audio::PlanarView view;
        view.channels[0] = out;
        view.channelCount = 1;
        view.frameCount = VoiceFrameSamples;
        generator.Value()->Generate(view);
        float peak = 0.0f;
        for (const float sample : out) {
            peak = math::Max(peak, math::Abs(sample));
        }

        heard += peak > 0.005f ? 1 : 0;
    }

    const VoiceReceiverStats stats = receiver.Value()->Stats();
    // 말한 시간만큼 들린다(끝의 은닉 100 ms까지).
    CHECK(heard >= SpokenFrames - 3);
    CHECK(heard <= SpokenFrames + 6);
    CHECK(stats.overflow == 0);
    CHECK(stats.restarted == 0);
    CHECK(stats.duplicate + stats.late > 0);
    CHECK(stats.recovered + stats.concealed >= network.lost - 2);
    CHECK(stats.recovered > stats.concealed);
    CHECK(stats.decoded >= network.sent - network.lost - 3);
    // 끝난 뒤에는 조용하고 말하는 중이 아니다.
    CHECK(receiver.Value()->Level() == 0.0f);
    CHECK(!receiver.Value()->IsTalking((1000 + AllFrames * VoiceFrameMilliseconds) * Millisecond));
}

} // namespace voice_round_trip_tests_file
