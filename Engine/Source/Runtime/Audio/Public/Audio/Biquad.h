#pragma once

#include <Audio/AudioBuffer.h>

// 2차 IIR 필터(biquad)다(Docs/Design/AudioSystem 3.47.2절). UE Audio::FBiquadFilter의 계수식
// (CalculateBiquadCoefficients — RBJ 식, float 계산)과 direct form I 처리에 해당한다. 버스 EQ·
// dynamics key shelf가 쓴다. AudioRT에서 무할당·무잠금이다.
//
// 사용 예:
//   Biquad band(2);
//   band.SetParameters(BiquadType::ParametricEq, 48000, 1000.0f, 1.0f, 6.0f);
//   band.Process(bus.View(frames));
namespace rocks::audio {

// 필터 종류다(UE EBiquadFilter와 순서·뜻이 같다).
enum class BiquadType : uint8 {
    Lowpass,
    Highpass,
    Bandpass,
    Notch,
    ParametricEq,
    LowShelf,
    HighShelf,
    AllPass,
    ButterworthLowpass,
    ButterworthHighpass
};

inline constexpr uint32 BiquadTypeCount = 10;

// 차단 주파수의 하한(Hz)과 나이퀴스트에 대한 상한 비율이다(UE ClampCutoffFrequency — [5,
// 0.9·fs/2]).
inline constexpr float MinBiquadFrequency = 5.0f;
inline constexpr float MaxBiquadNyquistRatio = 0.9f;

// 정규화한 계수다(a0 = 1). y = b0·x + b1·x₁ + b2·x₂ − a1·y₁ − a2·y₂. UE 이름(a = 분자, b = 분모)과
// 반대인 관례 이름이다(07장).
struct BiquadCoefficients {
    float b0 = 1.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
};

// type의 계수다(UE 식 그대로 — float). frequency는 [5, 0.9·fs/2]로 자른다. bandwidth는
// 옥타브(shelf는 쓰지 않는다), gainDb는 ParametricEq·shelf만 쓴다. 정규화 분모가 비유한이면 무음
// 계수(모두 0)다. sampleRate가 0이거나 값이 비유한이면 무음 계수다.
ROCKS_AUDIO_API BiquadCoefficients ComputeBiquad(BiquadType type, uint32 sampleRate,
                                                 float frequency, float bandwidthOctaves,
                                                 float gainDb) noexcept;

// Q에 해당하는 대역폭(옥타브)이다(UE GetBandwidthFromQ). q는 MinBandwidthQ 이상으로 자른다.
inline constexpr float MinBandwidthQ = 1.0e-4f;
ROCKS_AUDIO_API float BandwidthFromQ(float q) noexcept;

// 채널마다 상태를 가진 biquad다(채널 1–MaxOutputChannels, 상태는 객체 안 — 할당 없음).
class ROCKS_AUDIO_API Biquad {
public:
    // channels가 범위 밖이면 assert다. 처음 계수는 항등(통과)이다.
    explicit Biquad(uint32 channels = 1) noexcept;

    // 계수를 바꾼다. 값이 지금 값과 거의 같으면(상대 1e−8 — UE IsNearlyEqual) 다시 계산하지
    // 않는다. 상태는 유지한다.
    void SetParameters(BiquadType type, uint32 sampleRate, float frequency, float bandwidthOctaves,
                       float gainDb) noexcept;

    // 계수를 직접 둔다(상태는 유지한다).
    void SetCoefficients(const BiquadCoefficients& coefficients) noexcept;

    const BiquadCoefficients& Coefficients() const noexcept {
        return coefficients_;
    }

    // 제자리 처리다. view 채널 수는 ChannelCount() 이하여야 한다(넘으면 assert). 처리 뒤 상태가
    // 비유한이면 그 채널 상태를 0으로 되돌린다(UE는 회복하지 않는다 — 07장).
    void Process(const PlanarView& view) noexcept;

    // 상태(이전 입력·출력)를 0으로 지운다.
    void Reset() noexcept;

    uint32 ChannelCount() const noexcept {
        return channelCount_;
    }

private:
    struct State {
        float x1 = 0.0f;
        float x2 = 0.0f;
        float y1 = 0.0f;
        float y2 = 0.0f;
    };

    BiquadCoefficients coefficients_;
    State states_[MaxOutputChannels];
    uint32 channelCount_ = 1;
    // 마지막으로 계산한 입력 값이다(같은 값 재계산 생략).
    bool hasParameters_ = false;
    BiquadType type_ = BiquadType::Lowpass;
    uint32 sampleRate_ = 0;
    float frequency_ = 0.0f;
    float bandwidth_ = 0.0f;
    float gainDb_ = 0.0f;
};

} // namespace rocks::audio
