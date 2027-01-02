#pragma once

#include <Audio/AudioEffect.h>

// delay 효과다(Docs/Design/AudioSystem 3.47.4절 — UE FSubmixEffectDelay·Audio::FDelay). 채널마다
// 분수 지연선(선형 보간), 100% wet. 길이 변화는 interpolation 시간 동안 frame마다 선형으로 옮긴다.
namespace rocks::audio {

class DelayEffect final : public AudioEffect {
public:
    // memory는 channels × capacity float(생성자가 소유를 넘겨받는다 — allocator로 돌려준다).
    DelayEffect(Allocator& allocator, float* memory, uint32 capacity, uint32 sampleRate,
                uint32 channels, const DelayEffectParams& params) noexcept;
    ~DelayEffect() override;

    DelayEffect(const DelayEffect&) = delete;
    DelayEffect& operator=(const DelayEffect&) = delete;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Delay;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    void Reset() noexcept override;

    uint32 Channels() const noexcept override {
        return channels_;
    }

    // 지연선은 frame 수 제한이 없다(블록 상한까지).
    uint32 MaxFrames() const noexcept override {
        return MaxBlockFrames;
    }

    // 다음 메아리까지의 시간이다(옮기는 중이면 긴 쪽).
    uint32 TailHoldFrames() const noexcept override;

    // 지연선 칸 수다(UE AudioBufferSize = (int)(최대 s × fs) + 1).
    static uint32 CapacityFor(float maximumDelayMs, uint32 sampleRate) noexcept;

private:
    // 목표 길이(ms)를 둔다. immediate면 바로, 아니면 interpolation frame 동안 옮긴다.
    void Target(float delayMs, bool immediate) noexcept;

    // 다음 frame의 지연(frame 수 — 분수)이다.
    float NextDelayFrames() noexcept;

    Allocator& allocator_;
    float* memory_ = nullptr;
    uint32 capacity_ = 0;
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
    uint32 writeIndex_ = 0;
    // 최대 길이(ms)와 옮김 시간(frame)이다.
    float maximumDelayMs_ = 0.0f;
    uint32 interpolationFrames_ = 0;
    // 선형 옮김: 시작·목표 길이(ms), 지난 frame, 옮김 frame 수, 지금 길이.
    float startMs_ = 0.0f;
    float targetMs_ = 0.0f;
    uint32 tick_ = 0;
    uint32 duration_ = 0;
    float currentMs_ = 0.0f;
};

} // namespace rocks::audio
