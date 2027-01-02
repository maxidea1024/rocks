#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/SampleDelayLine.h>

// chorus 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FChorus). 채널마다 지연선 하나(mono는
// 왼쪽·오른쪽 둘)와 모든 채널을 섞은 가운데 지연선 하나를 둔다. 삼각파 LFO 셋이 지연을 5–50 ms에서
// 옮긴다.
namespace rocks::audio {

class ChorusEffect final : public AudioEffect {
public:
    // memory는 LineCount(channels) × capacity float다(생성자가 소유를 넘겨받는다 — allocator로
    // 돌려준다).
    ChorusEffect(Allocator& allocator, float* memory, uint32 capacity, uint32 sampleRate,
                 uint32 channels, const ChorusEffectParams& params) noexcept;
    ~ChorusEffect() override;

    ChorusEffect(const ChorusEffect&) = delete;
    ChorusEffect& operator=(const ChorusEffect&) = delete;

    static uint32 LineCount(uint32 channels) noexcept;
    static uint32 CapacityFor(uint32 sampleRate) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Chorus;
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

    // 가장 긴 지연이다.
    uint32 TailHoldFrames() const noexcept override {
        return capacity_;
    }

private:
    // LFO다. 왼쪽과 오른쪽은 직교 위상이고 서로 반대다.
    enum Voice : uint32 {
        Left,
        Center,
        Right,
        VoiceCount
    };

    void Apply(const ChorusEffectParams& params) noexcept;
    float NextDepth() noexcept;
    float* Samples(uint32 line) noexcept;

    Allocator& allocator_;
    float* memory_ = nullptr;
    uint32 capacity_ = 0;
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
    // 마지막 줄이 가운데다.
    uint32 lineCount_ = 0;
    DelayLine lines_[MaxOutputChannels + 1];
    double phases_[VoiceCount] = {};
    double increments_[VoiceCount] = {};
    ChorusEffectParams params_;
    // 깊이는 표본마다 조금씩 옮긴다(지연이 뛰면 딱 소리가 난다).
    float depth_ = 0.0f;
    float depthStep_ = 0.0f;
    uint32 depthFrames_ = 0;
};

} // namespace rocks::audio
