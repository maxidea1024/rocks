#include <AudioOpus/OpusVoiceCodec.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <VoiceChat/Tests/VoiceTestSignal.h>
#include <VoiceChat/VoicePacket.h>

// 음성 Opus codec의 시험이다(Docs/Design/AudioSystem 3.69.2·3.69.9절). FEC가 실제로 들어가는지를
// 본다 — 설정 하나만 어긋나도 FEC는 조용히 사라지고 은닉이 그 자리를 채운다.
using namespace rocks;
namespace opus_voice_codec_tests_file {

using namespace rocks::voicechat;

namespace {

constexpr uint32 SpeechFrames = 100;

void MakeSpeech(Array<float>& out) noexcept {
    if (!out.TryResize(SpeechFrames * VoiceFrameSamples)) {
        platform::Fatal("Voice test signal was not allocated");
    }

    testcodec::SpeechSignal speech;
    for (float& sample : out) {
        sample = speech.Next();
    }
}

UniquePtr<VoiceEncoder> MakeEncoder(Allocator& allocator,
                                    uint32 bitrate = DefaultVoiceBitrate) noexcept {
    auto made = audio::CreateOpusVoiceEncoder(allocator, bitrate);
    if (!made) {
        platform::Fatal("Opus voice encoder was not created");
    }

    return Move(made.Value());
}

UniquePtr<VoiceDecoder> MakeDecoder(Allocator& allocator) noexcept {
    auto made = audio::CreateOpusVoiceDecoder(allocator);
    if (!made) {
        platform::Fatal("Opus voice decoder was not created");
    }

    return Move(made.Value());
}

struct Packet {
    uint8 bytes[MaxVoicePayloadBytes] = {};
    uint32 size = 0;

    Span<const uint8> View() const noexcept {
        return Span<const uint8>(bytes, size);
    }
};

void EncodeSpeech(Allocator& allocator, Array<Packet>& out) noexcept {
    Array<float> speech(allocator);
    MakeSpeech(speech);
    auto encoder = MakeEncoder(allocator);
    if (!out.TryResize(SpeechFrames)) {
        platform::Fatal("Voice test packets were not allocated");
    }

    for (uint32 frame = 0; frame < SpeechFrames; ++frame) {
        const auto encoded = encoder->Encode(
            Span<const float>(speech.Data() + frame * VoiceFrameSamples, VoiceFrameSamples),
            Span<uint8>(out[frame].bytes));
        REQUIRE(encoded);
        out[frame].size = encoded.Value();
    }
}

double DifferenceEnergy(const float* first, const float* second) noexcept {
    double energy = 0.0;
    for (uint32 index = 0; index < VoiceFrameSamples; ++index) {
        const double difference = static_cast<double>(first[index]) - second[index];
        energy += difference * difference;
    }

    return energy;
}

bool IsInRange(Span<const float> samples) noexcept {
    for (const float sample : samples) {
        if (!(sample >= -1.0f && sample <= 1.0f)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(OpusVoiceCodec_ForwardErrorIsPresentAndBeatsConcealment) {
    SystemAllocator allocator;
    Array<Packet> packets(allocator);
    EncodeSpeech(allocator, packets);
    // 묶음 하나마다: 온전히 푼 소리, 그 묶음을 잃고 FEC로 되살린 소리, 은닉한 소리를 견준다.
    uint32 recovered = 0;
    double forwardError = 0.0;
    double concealed = 0.0;
    for (uint32 lost = 10; lost + 1 < SpeechFrames; lost += 3) {
        float intact[VoiceFrameSamples];
        float repaired[VoiceFrameSamples];
        float hidden[VoiceFrameSamples];
        auto reference = MakeDecoder(allocator);
        auto repair = MakeDecoder(allocator);
        auto hide = MakeDecoder(allocator);
        for (uint32 frame = 0; frame < lost; ++frame) {
            CHECK(reference->Decode(packets[frame].View(), Span<float>(intact)) ==
                  VoiceDecodeResult::Decoded);
            (void)repair->Decode(packets[frame].View(), Span<float>(repaired));
            (void)hide->Decode(packets[frame].View(), Span<float>(hidden));
        }

        (void)reference->Decode(packets[lost].View(), Span<float>(intact));
        hide->Conceal(Span<float>(hidden));
        if (repair->DecodeForwardError(packets[lost + 1].View(), Span<float>(repaired)) !=
            VoiceDecodeResult::Recovered) {
            continue;
        }

        ++recovered;
        forwardError += DifferenceEnergy(intact, repaired);
        concealed += DifferenceEnergy(intact, hidden);
        // 되살린 뒤에 그 다음 묶음을 이어서 푼다.
        CHECK(repair->Decode(packets[lost + 1].View(), Span<float>(repaired)) ==
              VoiceDecodeResult::Decoded);
    }

    CHECK(recovered >= 15);
    CHECK(forwardError < concealed * 0.5);
}

TEST(OpusVoiceCodec_ReportsConcealmentWhenThereIsNoForwardError) {
    // 조용한 소리에는 FEC가 실리지 않는다. libopus는 그래도 성공을 돌려준다.
    SystemAllocator allocator;
    auto encoder = MakeEncoder(allocator);
    auto decoder = MakeDecoder(allocator);
    const float silence[VoiceFrameSamples] = {};
    float out[VoiceFrameSamples];
    for (uint32 frame = 0; frame < 5; ++frame) {
        Packet packet;
        const auto encoded = encoder->Encode(Span<const float>(silence), Span<uint8>(packet.bytes));
        REQUIRE(encoded);
        packet.size = encoded.Value();
        CHECK(decoder->DecodeForwardError(packet.View(), Span<float>(out)) ==
              VoiceDecodeResult::Concealed);
        CHECK(decoder->Decode(packet.View(), Span<float>(out)) == VoiceDecodeResult::Decoded);
    }
}

TEST(OpusVoiceCodec_FillsTheFrameForBrokenPackets) {
    SystemAllocator allocator;
    Array<Packet> packets(allocator);
    EncodeSpeech(allocator, packets);
    auto decoder = MakeDecoder(allocator);
    float out[VoiceFrameSamples];
    for (uint32 frame = 0; frame < 10; ++frame) {
        (void)decoder->Decode(packets[frame].View(), Span<float>(out));
    }

    const auto concealedAndFilled = [&](Span<const uint8> payload) noexcept {
        for (float& sample : out) {
            sample = 5.0f;
        }

        const bool concealed =
            decoder->Decode(payload, Span<float>(out)) == VoiceDecodeResult::Concealed;
        return concealed && IsInRange(Span<const float>(out));
    };

    CHECK(concealedAndFilled(Span<const uint8>()));
    // TOC만 바꿔 10 ms와 60 ms라고 말하는 SILK 묶음이다.
    Packet wrong = packets[10];
    wrong.bytes[0] = static_cast<uint8>((wrong.bytes[0] & 0x07) | (8 << 3));
    CHECK(concealedAndFilled(wrong.View()));
    wrong.bytes[0] = static_cast<uint8>((wrong.bytes[0] & 0x07) | (11 << 3));
    CHECK(concealedAndFilled(wrong.View()));
    // 상한보다 긴 묶음이다.
    uint8 tooLong[MaxVoicePayloadBytes + 1] = {};
    CHECK(concealedAndFilled(Span<const uint8>(tooLong)));
    // 아무 byte나 넣어도 범위를 지킨다.
    uint32 state = 12345;
    bool inRange = true;
    for (uint32 round = 0; round < 500; ++round) {
        Packet noise;
        noise.size = round % MaxVoicePayloadBytes + 1;
        for (uint32 index = 0; index < noise.size; ++index) {
            state = state * 1664525u + 1013904223u;
            noise.bytes[index] = static_cast<uint8>(state >> 24);
        }

        (void)decoder->Decode(noise.View(), Span<float>(out));
        inRange = inRange && IsInRange(Span<const float>(out));
        (void)decoder->DecodeForwardError(noise.View(), Span<float>(out));
        inRange = inRange && IsInRange(Span<const float>(out));
    }

    CHECK(inRange);
}

TEST(OpusVoiceCodec_ChecksTheBitrateAndSizes) {
    SystemAllocator allocator;
    CHECK(audio::CreateOpusVoiceEncoder(allocator, MinVoiceBitrate - 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(audio::CreateOpusVoiceEncoder(allocator, MaxVoiceBitrate + 1).Error() ==
          ErrorCode::InvalidArgument);
    auto encoder = MakeEncoder(allocator, MaxVoiceBitrate);
    CHECK(encoder->SetBitrate(MinVoiceBitrate).IsOk());
    CHECK(encoder->SetBitrate(0).Error() == ErrorCode::InvalidArgument);
    const float pcm[VoiceFrameSamples] = {};
    uint8 out[MaxVoicePayloadBytes];
    CHECK(encoder->Encode(Span<const float>(pcm, 480), Span<uint8>(out)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(encoder->Encode(Span<const float>(pcm), Span<uint8>(out, 10)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(encoder->Encode(Span<const float>(pcm), Span<uint8>(out)).IsOk());
}

} // namespace opus_voice_codec_tests_file
