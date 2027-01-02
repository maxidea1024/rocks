#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/Biquad.h>

// phaser 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FPhaser). 채널마다 all-pass biquad 여섯 개를
// 차례로 지나고, LFO가 PhaserControlFrames마다 차단 주파수를 옮긴다.
namespace rocks::audio {

class PhaserEffect final : public AudioEffect {
public:
    PhaserEffect(uint32 sampleRate, uint32 channels, const PhaserEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Phaser;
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

private:
    static constexpr uint32 StageCount = 6;
    // LFO 두 개(직교 위상이면 홀수 채널이 둘째를 쓴다)다.
    static constexpr uint32 SweepCount = 2;

    struct Stage {
        float x1 = 0.0f;
        float x2 = 0.0f;
        float y1 = 0.0f;
        float y2 = 0.0f;
    };

    struct Channel {
        Stage stages[StageCount];
        float feedback = 0.0f;
    };

    void Sweep() noexcept;

    PhaserEffectParams params_;
    ControlLfoState lfos_[SweepCount];
    BiquadCoefficients coefficients_[SweepCount][StageCount];
    Channel states_[MaxOutputChannels];
    // 다음 LFO 값까지 지난 frame 수다.
    uint32 controlFrame_ = 0;
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
