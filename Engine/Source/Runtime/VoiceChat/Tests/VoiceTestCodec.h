#pragma once

#include <Core/Move.h>
#include <VoiceChat/VoiceCodec.h>
#include <VoiceChat/VoicePacket.h>

// 음성 채팅 시험의 가짜 codec이다(Docs/Design/AudioSystem 3.69.9절). 20 ms를 상수 하나로 압축한다:
// payload = [첫 표본 × 100, 마지막 표본 × 100, 앞 20 ms의 첫 표본 × 100(FEC), FEC 있음]. 그래서
// 시험이 낸 소리만 보고 어느 묶음이 어떻게 풀렸는지 안다.
namespace rocks::voicechat::testcodec {

inline constexpr uint32 TestPayloadBytes = 4;
// 은닉은 이 값을 낸다.
inline constexpr float ConcealedSample = -0.5f;

inline uint8 PackSample(float sample) noexcept {
    return static_cast<uint8>(static_cast<int32>(sample * 100.0f + (sample < 0 ? -0.5f : 0.5f)) +
                              128);
}

inline float UnpackSample(uint8 value) noexcept {
    return static_cast<float>(static_cast<int32>(value) - 128) / 100.0f;
}

class TestVoiceEncoder final : public VoiceEncoder {
public:
    explicit TestVoiceEncoder(uint32& resets) noexcept : resets_(resets) {
    }

    Result<uint32> Encode(Span<const float> pcm, Span<uint8> out) noexcept override {
        out[0] = PackSample(pcm[0]);
        out[1] = PackSample(pcm.Last());
        out[2] = previous_;
        out[3] = 1;
        previous_ = out[0];
        return Result<uint32>::Success(TestPayloadBytes);
    }

    Result<void> SetBitrate(uint32) noexcept override {
        return Result<void>::Success();
    }

    void Reset() noexcept override {
        ++resets_;
    }

private:
    uint32& resets_;
    uint8 previous_ = PackSample(0.0f);
};

class TestVoiceDecoder final : public VoiceDecoder {
public:
    explicit TestVoiceDecoder(uint32& resets) noexcept : resets_(resets) {
    }

    VoiceDecodeResult Decode(Span<const uint8> payload, Span<float> out) noexcept override {
        if (payload.Size() != TestPayloadBytes) {
            Conceal(out);
            return VoiceDecodeResult::Concealed;
        }

        Fill(out, UnpackSample(payload[0]));
        return VoiceDecodeResult::Decoded;
    }

    VoiceDecodeResult DecodeForwardError(Span<const uint8> nextPayload,
                                         Span<float> out) noexcept override {
        if (nextPayload.Size() != TestPayloadBytes || nextPayload[3] == 0) {
            Conceal(out);
            return VoiceDecodeResult::Concealed;
        }

        Fill(out, UnpackSample(nextPayload[2]));
        return VoiceDecodeResult::Recovered;
    }

    void Conceal(Span<float> out) noexcept override {
        Fill(out, ConcealedSample);
    }

    void Reset() noexcept override {
        ++resets_;
    }

private:
    static void Fill(Span<float> out, float value) noexcept {
        for (float& sample : out) {
            sample = value;
        }
    }

    uint32& resets_;
};

} // namespace rocks::voicechat::testcodec
