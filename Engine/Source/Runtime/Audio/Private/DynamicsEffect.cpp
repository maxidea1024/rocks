#include "DynamicsEffect.h"

#include <Core/Assert.h>
#include <Core/Move.h>

// dynamics 효과다(Docs/Design/AudioSystem 3.47.4절).
namespace rocks::audio {

DynamicsEffect::DynamicsEffect(DynamicsProcessor processor, bool bypass) noexcept
    : processor_(Move(processor)), bypass_(bypass) {
}

void DynamicsEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Dynamics);
    // 값은 ValidateAudioEffectParams를 통과했다(처리기 범위의 부분 집합).
    const Result<void> applied = processor_.SetSettings(params.dynamics.settings);
    ROCKS_ASSERT(applied);
    (void)applied;
    bypass_ = params.dynamics.bypass;
}

void DynamicsEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                             const PlanarView& output) noexcept {
    ROCKS_ASSERT(input.channelCount == output.channelCount &&
                 input.frameCount == output.frameCount);
    for (uint32 channel = 0; channel < output.channelCount; ++channel) {
        const float* source = input.channels[channel];
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            target[frame] = source[frame];
        }
    }

    // bypass는 복사다(UE).
    if (bypass_) {
        return;
    }

    processor_.Process(output, key);
}

void DynamicsEffect::Reset() noexcept {
    processor_.Reset();
}

} // namespace rocks::audio
