#include <AudioOpus/OpusVoiceCodec.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <VoiceChat/VoicePacket.h>

#include <opus.h>

namespace rocks::audio {

namespace {

using voicechat::MaxVoiceBitrate;
using voicechat::MaxVoicePayloadBytes;
using voicechat::MinVoiceBitrate;
using voicechat::VoiceDecodeResult;
using voicechat::VoiceFrameSamples;
using voicechat::VoiceSampleRate;

// libopus 상태 정렬이다(구조체에 포인터·float 배열이 있다).
constexpr usize OpusVoiceStateAlignment = 16;
constexpr int OpusVoiceChannels = 1;
constexpr int OpusVoiceComplexity = 5;
// 이 값이 0–5%면 24 kbps에서 FEC가 하나도 들어가지 않는다(3.69.5절 측정).
constexpr int OpusVoiceExpectedLossPercent = 10;

// allocator로 잡은 libopus 상태다.
class OpusVoiceState {
public:
    explicit OpusVoiceState(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~OpusVoiceState() {
        if (data_ != nullptr) {
            (void)allocator_.Deallocate(data_);
        }
    }

    OpusVoiceState(const OpusVoiceState&) = delete;
    OpusVoiceState& operator=(const OpusVoiceState&) = delete;

    Result<void> Allocate(int bytes) noexcept {
        if (bytes <= 0) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto allocated = allocator_.Allocate(static_cast<usize>(bytes), OpusVoiceStateAlignment);
        if (!allocated) {
            return Result<void>::Failure(allocated.Error());
        }

        data_ = allocated.Value();
        return Result<void>::Success();
    }

    void* Data() const noexcept {
        return data_;
    }

private:
    Allocator& allocator_;
    void* data_ = nullptr;
};

class OpusVoiceEncoder final : public voicechat::VoiceEncoder {
public:
    explicit OpusVoiceEncoder(Allocator& allocator) noexcept : state_(allocator) {
    }

    Result<void> Open(uint32 bitsPerSecond) noexcept {
        if (auto allocated = state_.Allocate(opus_encoder_get_size(OpusVoiceChannels));
            !allocated) {
            return allocated;
        }

        OpusEncoder* encoder = Encoder();
        if (opus_encoder_init(encoder, static_cast<opus_int32>(VoiceSampleRate), OpusVoiceChannels,
                              OPUS_APPLICATION_VOIP) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_VBR(1)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_VBR_CONSTRAINT(0)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(OpusVoiceComplexity)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(OpusVoiceExpectedLossPercent)) !=
                OPUS_OK) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return SetBitrate(bitsPerSecond);
    }

    Result<uint32> Encode(Span<const float> pcm, Span<uint8> out) noexcept override {
        if (pcm.Size() != VoiceFrameSamples || out.Size() < MaxVoicePayloadBytes) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        const opus_int32 bytes =
            opus_encode_float(Encoder(), pcm.Data(), static_cast<int>(VoiceFrameSamples),
                              out.Data(), static_cast<opus_int32>(MaxVoicePayloadBytes));
        return bytes > 0 ? Result<uint32>::Success(static_cast<uint32>(bytes))
                         : Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetBitrate(uint32 bitsPerSecond) noexcept override {
        if (bitsPerSecond < MinVoiceBitrate || bitsPerSecond > MaxVoiceBitrate) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return opus_encoder_ctl(Encoder(),
                                OPUS_SET_BITRATE(static_cast<opus_int32>(bitsPerSecond))) == OPUS_OK
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::Unsupported);
    }

    void Reset() noexcept override {
        (void)opus_encoder_ctl(Encoder(), OPUS_RESET_STATE);
    }

private:
    OpusEncoder* Encoder() const noexcept {
        return static_cast<OpusEncoder*>(state_.Data());
    }

    OpusVoiceState state_;
};

class OpusVoiceDecoder final : public voicechat::VoiceDecoder {
public:
    explicit OpusVoiceDecoder(Allocator& allocator) noexcept : state_(allocator) {
    }

    Result<void> Open() noexcept {
        if (auto allocated = state_.Allocate(opus_decoder_get_size(OpusVoiceChannels));
            !allocated) {
            return allocated;
        }

        return opus_decoder_init(Decoder(), static_cast<opus_int32>(VoiceSampleRate),
                                 OpusVoiceChannels) == OPUS_OK
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::Unsupported);
    }

    VoiceDecodeResult Decode(Span<const uint8> payload, Span<float> out) noexcept override {
        if (!IsOneFrame(payload) || !Run(payload, out, 0)) {
            Conceal(out);
            return VoiceDecodeResult::Concealed;
        }

        return VoiceDecodeResult::Decoded;
    }

    VoiceDecodeResult DecodeForwardError(Span<const uint8> nextPayload,
                                         Span<float> out) noexcept override {
        // FEC가 없는 묶음에도 libopus는 은닉으로 채우고 성공을 돌려주므로 먼저 본다.
        if (!IsOneFrame(nextPayload) ||
            opus_packet_has_lbrr(nextPayload.Data(), static_cast<opus_int32>(nextPayload.Size())) !=
                1 ||
            !Run(nextPayload, out, 1)) {
            Conceal(out);
            return VoiceDecodeResult::Concealed;
        }

        return VoiceDecodeResult::Recovered;
    }

    void Conceal(Span<float> out) noexcept override {
        if (!Run(Span<const uint8>(), out, 0)) {
            platform::MemorySet(out.Data(), 0, out.ByteCount());
        }
    }

    void Reset() noexcept override {
        (void)opus_decoder_ctl(Decoder(), OPUS_RESET_STATE);
    }

private:
    OpusDecoder* Decoder() const noexcept {
        return static_cast<OpusDecoder*>(state_.Data());
    }

    // 원격 묶음이 정확히 20 ms인가다. 다르면 디코더의 상태를 건드리지 않는다.
    static bool IsOneFrame(Span<const uint8> payload) noexcept {
        return !payload.IsEmpty() && payload.Size() <= MaxVoicePayloadBytes &&
               opus_packet_get_nb_samples(payload.Data(), static_cast<opus_int32>(payload.Size()),
                                          static_cast<opus_int32>(VoiceSampleRate)) ==
                   static_cast<int>(VoiceFrameSamples);
    }

    // payload가 비면 손실 은닉이다. float 디코드는 [-1, 1] 밖을 자르지 않으므로 여기서 자른다.
    bool Run(Span<const uint8> payload, Span<float> out, int forwardError) noexcept {
        if (opus_decode_float(Decoder(), payload.Data(), static_cast<opus_int32>(payload.Size()),
                              out.Data(), static_cast<int>(VoiceFrameSamples),
                              forwardError) != static_cast<int>(VoiceFrameSamples)) {
            return false;
        }

        for (float& sample : out) {
            sample = math::IsFinite(sample) ? math::Clamp(sample, -1.0f, 1.0f) : 0.0f;
        }

        return true;
    }

    OpusVoiceState state_;
};

} // namespace

Result<UniquePtr<voicechat::VoiceEncoder>> CreateOpusVoiceEncoder(Allocator& allocator,
                                                                  uint32 bitsPerSecond) noexcept {
    using Made = Result<UniquePtr<voicechat::VoiceEncoder>>;
    auto made = UniquePtr<OpusVoiceEncoder>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto opened = made.Value()->Open(bitsPerSecond); !opened) {
        return Made::Failure(opened.Error());
    }

    return Made::Success(UniquePtr<voicechat::VoiceEncoder>(Move(made.Value())));
}

Result<UniquePtr<voicechat::VoiceDecoder>> CreateOpusVoiceDecoder(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<voicechat::VoiceDecoder>>;
    auto made = UniquePtr<OpusVoiceDecoder>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto opened = made.Value()->Open(); !opened) {
        return Made::Failure(opened.Error());
    }

    return Made::Success(UniquePtr<voicechat::VoiceDecoder>(Move(made.Value())));
}

} // namespace rocks::audio
