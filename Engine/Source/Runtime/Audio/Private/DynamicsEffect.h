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

    uint32 Channels() const noexcept override {
        return processor_.ChannelCount();
    }

    // 처리기는 큰 블록을 나눠 처리한다(블록 상한까지).
    uint32 MaxFrames() const noexcept override {
        return MaxBlockFrames;
    }

    // lookahead만큼 늦게 나온다.
    uint32 TailHoldFrames() const noexcept override {
        return bypass_ ? 0 : processor_.LookaheadFrames();
    }

private:
    DynamicsProcessor processor_;
    bool bypass_ = false;
};

} // namespace rocks::audio
