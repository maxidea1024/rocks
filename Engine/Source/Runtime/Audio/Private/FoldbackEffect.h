#pragma once

#include <Audio/AudioEffect.h>

// foldback 왜곡 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FSourceEffectFoldbackDistortion).
// 상태가 없다.
namespace rocks::audio {

class FoldbackEffect final : public AudioEffect {
public:
    FoldbackEffect(uint32 channels, const FoldbackEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Foldback;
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
    void Apply(const FoldbackEffectParams& params) noexcept;

    double inputGain_ = 1.0;
    double threshold_ = 1.0;
    double outputGain_ = 1.0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
