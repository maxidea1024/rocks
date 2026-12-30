#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundTruePeak.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

constexpr uint32 KernelTaps = 12;
// 표본 자리의 값은 표본 그대로라 계산하지 않는다.
constexpr uint32 KernelPhases = TruePeakOversampling - 1;

// 두 표본 사이를 채우는 창 씌운 sinc다. 위상마다 합이 1이다.
struct Kernel {
    Kernel() noexcept {
        for (uint32 phase = 0; phase < KernelPhases; ++phase) {
            const float between =
                static_cast<float>(phase + 1) / static_cast<float>(TruePeakOversampling);
            float sum = 0.0f;
            for (uint32 tap = 0; tap < KernelTaps; ++tap) {
                // 사이 값은 tap Half-1과 Half 가운데에 있다.
                constexpr float Half = static_cast<float>(KernelTaps) * 0.5f;
                const float distance = static_cast<float>(tap) - (Half - 1.0f) - between;
                const float angle = math::Pi<float> * distance;
                const float window = 0.5f + 0.5f * math::Cos(angle / Half);
                values[phase][tap] = math::Sin(angle) / angle * window;
                sum += values[phase][tap];
            }

            for (float& value : values[phase]) {
                value /= sum;
            }
        }
    }

    float values[KernelPhases][KernelTaps];
};

} // namespace

void SoundTruePeak::Process(const float* samples, uint32 frames) noexcept {
    static_assert(Taps == KernelTaps);
    static const Kernel kernel;
    for (uint32 frame = 0; frame < frames; ++frame) {
        history_[at_] = samples[frame];
        history_[at_ + Taps] = samples[frame];
        at_ = at_ + 1 == Taps ? 0 : at_ + 1;
        peak_ = math::Max(peak_, math::Abs(samples[frame]));
        if (settle_ != 0) {
            --settle_;
            continue;
        }

        const float* recent = history_ + at_;
        for (const auto& phase : kernel.values) {
            float value = 0.0f;
            for (uint32 tap = 0; tap < Taps; ++tap) {
                value += phase[tap] * recent[tap];
            }

            peak_ = math::Max(peak_, math::Abs(value));
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
