#pragma once

#include <Audio/AudioEffect.h>

// dynamics 효과다(Docs/Design/AudioSystem 3.47.4절 — UE FSubmixEffectDynamicsProcessor).
// DynamicsProcessor를 감싸 외부 key·bypass를 더한다.
namespace rocks::audio {

class DynamicsEffect final : public AudioEffect {
public:
    DynamicsEffect(DynamicsProcessor processor, bool bypass) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Dynamics;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    void Reset() noexcept override;

private:
    DynamicsProcessor processor_;
    bool bypass_ = false;
};

} // namespace rocks::audio
