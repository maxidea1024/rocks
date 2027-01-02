#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/Biquad.h>
#include <Audio/SampleDelayLine.h>

// stereo delay 효과다(Docs/Design/AudioSystem 3.72.4절 — UE Audio::FDelayStereo). 왼쪽과 오른쪽에
// 지연선을 하나씩 두고, 되먹임이 지나는 자리에 필터를 건다. mono는 mode가 없는 delay다. 셋째
// 채널부터는 그대로 지나간다.
namespace rocks::audio {

class StereoDelayEffect final : public AudioEffect {
public:
    // memory는 LineCount(channels) × capacity float다(생성자가 소유를 넘겨받는다 — allocator로
    // 돌려준다).
    StereoDelayEffect(Allocator& allocator, float* memory, uint32 capacity, uint32 sampleRate,
                      uint32 channels, const StereoDelayEffectParams& params) noexcept;
    ~StereoDelayEffect() override;

    StereoDelayEffect(const StereoDelayEffect&) = delete;
    StereoDelayEffect& operator=(const StereoDelayEffect&) = delete;

    static uint32 LineCount(uint32 channels) noexcept;
    static uint32 CapacityFor(uint32 sampleRate) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::StereoDelay;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    void Reset() noexcept override;

    uint32 Channels() const noexcept override {
        return channels_;
    }

    uint32 MaxFrames() const noexcept override {
        return MaxBlockFrames;
    }

    // 다음 메아리까지의 시간이다(옮기는 중이면 긴 쪽).
    uint32 TailHoldFrames() const noexcept override;

private:
    static constexpr uint32 MaxLines = 2;

    // 되먹임이 지나는 필터의 이전 입력과 출력이다.
    struct FilterState {
        float x1 = 0.0f;
        float x2 = 0.0f;
        float y1 = 0.0f;
        float y2 = 0.0f;
    };

    void Apply(const StereoDelayEffectParams& params) noexcept;
    // 지금 자리와 옮겨 갈 자리를 섞어 읽는다. minimum보다 짧은 지연은 늘린다.
    float Read(uint32 line, double minimum) const noexcept;
    float Filter(uint32 line, float input) noexcept;

    Allocator& allocator_;
    float* memory_ = nullptr;
    uint32 capacity_ = 0;
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
    uint32 lineCount_ = 0;
    DelayLine lines_[MaxLines];
    FilterState filters_[MaxLines];
    BiquadCoefficients coefficients_;
    StereoDelayEffectParams params_;
    // 되먹임이 커지지 않게 필터의 공명만큼 낮춘 이득이다.
    float feedback_ = 0.0f;
    // 지연(frame)이다: 지금 자리, 옮겨 가는 자리, 마지막으로 정한 값.
    double current_[MaxLines] = {};
    double next_[MaxLines] = {};
    double target_[MaxLines] = {};
    uint32 fadeFrames_ = 0;
    uint32 fadePosition_ = 0;
    bool fading_ = false;
};

} // namespace rocks::audio
