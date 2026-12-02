#pragma once

#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>

// 제어 매개변수 — 로그 주파수 20–20000 Hz, max, 기본 n 0(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterHPFFrequency).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlHighPassParameter final
    : public ControlFilterFrequencyParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlHighPassParameter(Allocator& allocator) noexcept
        : ControlFilterFrequencyParameter(allocator) {
        defaultNormalized = 0.0f;
    }

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
