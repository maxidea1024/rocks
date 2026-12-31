#pragma once

#include <Audio/PartitionedConvolution.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

// 임펄스 응답(IR) 표본과 스냅숏이다(Docs/Design/AudioSystem 3.56.4절). 에셋(ImpulseResponse.h)과
// 버스 효과 값(BusEffectTypes.h)이 같이 쓴다.
namespace rocks {

// IR 정규화 값(dB)의 기본·범위다(UE NormalizationVolumeDb −24, [−60, 15]).
inline constexpr float DefaultImpulseNormalizationDb = -24.0f;
inline constexpr float MinImpulseNormalizationDb = -60.0f;
inline constexpr float MaxImpulseNormalizationDb = 15.0f;

// 올린 IR 표본이다(불변 — 스냅숏들이 공유한다). planar float이고 채널 c는 Channel(c)부터 frame
// 수만큼 이다.
class ROCKS_AUDIOASSETS_API ImpulseResponseSamples {
public:
    // planar float 사본을 만든다(시험·에디터 메모리 생성). 오류: 채널이 1·2·4·6·8이 아님
    // Unsupported, rate 0·planar 길이가 채널 × frame과 다름·비유한 표본 InvalidArgument, 할당 실패
    // OutOfMemory. frame 0은 받는다(무음 IR).
    [[nodiscard]] static Result<SharedPtr<const ImpulseResponseSamples>>
    TryCreate(Allocator& allocator, uint32 channels, uint32 sampleRate, uint32 frames,
              Span<const float> planar) noexcept;

    // samples bulk byte(float32 planar LE)를 푼다. 오류: 채널이 1·2·4·6·8이 아님 Unsupported, rate
    // 0· byte 수가 채널 × frame × 4와 다름·비유한 표본 CorruptData, 할당 실패 OutOfMemory.
    [[nodiscard]] static Result<SharedPtr<const ImpulseResponseSamples>>
    TryDecode(Allocator& allocator, uint32 channels, uint32 sampleRate, uint32 frames,
              Span<const uint8> bytes) noexcept;

    // 채널 하나의 표본을 samples bulk의 byte(float32 LE)로 바꿔 bytes 뒤에 붙인다. 채널 차례로
    // 부르면 TryDecode가 푸는 bulk가 된다. 오류: 할당 실패 OutOfMemory(bytes는 그대로다).
    static Result<void> AppendBytes(Span<const float> channel, Array<uint8>& bytes) noexcept;

    explicit ImpulseResponseSamples(Allocator& allocator) noexcept : samples_(allocator) {
    }

    uint32 ChannelCount() const noexcept {
        return channels_;
    }

    uint32 SampleRate() const noexcept {
        return sampleRate_;
    }

    uint32 FrameCount() const noexcept {
        return frames_;
    }

    const float* Channel(uint32 channel) const noexcept {
        return samples_.Data() + static_cast<usize>(channel) * frames_;
    }

    // 표본 byte 수다(진단).
    usize ByteSize() const noexcept {
        return samples_.Size() * sizeof(float);
    }

private:
    Array<float> samples_;
    uint32 channels_ = 0;
    uint32 sampleRate_ = 0;
    uint32 frames_ = 0;
};

// IR 스냅숏이다(불변 — 설정 필드를 바꾸면 새 스냅숏, 같으면 같은 주소). 엔진은 이 주소와 분할 크기·
// mix rate로 분할 스펙트럼을 캐시해 공유한다(3.56.3절).
struct ROCKS_AUDIOASSETS_API ImpulseResponseData {
    SharedPtr<const ImpulseResponseSamples> samples;
    float normalizationVolumeDb = DefaultImpulseNormalizationDb;
    bool trueStereo = false;

    // normalizationVolumeDb의 선형값이다(convolution 효과 normalizationGain).
    float NormalizationGain() const noexcept;

    // audio::PartitionedImpulse 원본이다(channels는 채널 포인터를 담을 칸 — source가 가리킨다).
    audio::ImpulseSource Source(const float* (&channels)[audio::MaxClipChannels]) const noexcept;
};

using ImpulseResponseRef = SharedPtr<const ImpulseResponseData>;

// 스냅숏 값 검사다: 표본 있음, 채널 1·2·4·6·8, trueStereo는 2·4·8채널만, normalization 범위 안.
// 오류: 표본 없음 NotReady, 그 밖 InvalidArgument.
ROCKS_AUDIOASSETS_API Result<void>
ValidateImpulseResponseData(const ImpulseResponseData& data) noexcept;

} // namespace rocks
