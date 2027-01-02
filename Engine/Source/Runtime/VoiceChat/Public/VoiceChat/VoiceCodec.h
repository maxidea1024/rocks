#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>

// 음성 codec의 인터페이스와 등록부다(Docs/Design/AudioSystem 3.69.2절). VoiceChat은 서버에도
// 링크되므로 Opus를 모른다. ClientOnly 모듈 AudioOpus가 시작할 때 구현을 등록한다.
//
// 사용 예(클라이언트):
//   const auto* codecs = services.Find<VoiceCodecRegistry>();
//   if (codecs == nullptr || !codecs->IsAvailable()) { ... Unsupported ... }
//   auto encoder = codecs->CreateEncoder(allocator, DefaultVoiceBitrate);
//   auto decoder = codecs->CreateDecoder(allocator);
namespace rocks::voicechat {

// 비트레이트(초당 bit)의 기본값과 범위다. 아래쪽 한계보다 낮으면 Opus가 FEC를 넣지 않는다.
inline constexpr uint32 DefaultVoiceBitrate = 24000;
inline constexpr uint32 MinVoiceBitrate = 20000;
inline constexpr uint32 MaxVoiceBitrate = 64000;

// 20 ms를 어떻게 채웠는지다.
enum class VoiceDecodeResult : uint8 {
    // 묶음을 풀었다.
    Decoded,
    // 다음 묶음에 든 FEC로 되살렸다.
    Recovered,
    // 쓸 자료가 없어 손실 은닉으로 채웠다.
    Concealed
};

// 마이크 소리를 묶는 쪽이다. 게임 스레드가 쓴다.
class VoiceEncoder {
public:
    virtual ~VoiceEncoder() = default;

    // pcm(VoiceFrameSamples개)을 out(MaxVoicePayloadBytes 이상)에 압축하고 쓴 byte 수(1 이상)를
    // 돌려준다. 크기가 다르면 InvalidArgument, codec 오류는 Unsupported다.
    virtual Result<uint32> Encode(Span<const float> pcm, Span<uint8> out) noexcept = 0;
    // [MinVoiceBitrate, MaxVoiceBitrate] 밖은 InvalidArgument다.
    virtual Result<void> SetBitrate(uint32 bitsPerSecond) noexcept = 0;
    // 새 말을 시작하기 전에 상태를 비운다.
    virtual void Reset() noexcept = 0;
};

// 받은 묶음을 푸는 쪽이다. AudioRT가 쓰므로 할당·잠금·대기·로그가 없다. 세 함수 모두
// out(VoiceFrameSamples개)을 늘 다 채우고 값은 유한하며 [-1, 1]이다. payload는 원격에서 온 믿을 수
// 없는 자료다.
class VoiceDecoder {
public:
    virtual ~VoiceDecoder() = default;

    // 묶음을 푼다(Decoded). 길이가 20 ms가 아니거나 손상이면 은닉으로 채운다(Concealed).
    virtual VoiceDecodeResult Decode(Span<const uint8> payload, Span<float> out) noexcept = 0;
    // 잃은 20 ms를 바로 다음 묶음의 FEC로 되살린다(Recovered). FEC가 없으면 Concealed다. 그 다음
    // 묶음은 이어서 Decode로 푼다.
    virtual VoiceDecodeResult DecodeForwardError(Span<const uint8> nextPayload,
                                                 Span<float> out) noexcept = 0;
    virtual void Conceal(Span<float> out) noexcept = 0;
    // 새 말을 풀기 전에 상태를 비운다.
    virtual void Reset() noexcept = 0;
};

using VoiceEncoderFactory = Result<UniquePtr<VoiceEncoder>> (*)(Allocator& allocator,
                                                                uint32 bitsPerSecond) noexcept;
using VoiceDecoderFactory = Result<UniquePtr<VoiceDecoder>> (*)(Allocator& allocator) noexcept;

// 호스트가 모듈을 시작하기 전에 HostServices에 올리는 음성 codec 등록부다. 등록과 조회는 로더
// 스레드에서 한다. 만든 인코더와 디코더는 등록한 모듈이 내려가기 전에 놓아야 한다.
class VoiceCodecRegistry final {
public:
    // 구현을 바꾼다(둘 다 nullptr이면 지운다).
    void Set(VoiceEncoderFactory encoder, VoiceDecoderFactory decoder) noexcept {
        encoder_ = encoder;
        decoder_ = decoder;
    }

    bool IsAvailable() const noexcept {
        return encoder_ != nullptr && decoder_ != nullptr;
    }

    // 등록된 구현이 없으면 NotFound이고, 그 밖의 오류는 구현의 것이다.
    Result<UniquePtr<VoiceEncoder>> CreateEncoder(Allocator& allocator,
                                                  uint32 bitsPerSecond) const noexcept {
        return encoder_ != nullptr ? encoder_(allocator, bitsPerSecond)
                                   : Result<UniquePtr<VoiceEncoder>>::Failure(ErrorCode::NotFound);
    }

    Result<UniquePtr<VoiceDecoder>> CreateDecoder(Allocator& allocator) const noexcept {
        return decoder_ != nullptr ? decoder_(allocator)
                                   : Result<UniquePtr<VoiceDecoder>>::Failure(ErrorCode::NotFound);
    }

private:
    VoiceEncoderFactory encoder_ = nullptr;
    VoiceDecoderFactory decoder_ = nullptr;
};

} // namespace rocks::voicechat

ROCKS_DECLARE_HOST_SERVICE(rocks::voicechat::VoiceCodecRegistry, ROCKS_VOICECHAT_API)
