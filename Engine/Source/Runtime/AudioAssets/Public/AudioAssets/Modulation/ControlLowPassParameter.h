#pragma once

#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>

// 제어 매개변수 — 로그 주파수 20–20000 Hz, min(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterLPFFrequency).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlLowPassParameter final : public ControlFilterFrequencyParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlLowPassParameter(Allocator& allocator) noexcept
        : ControlFilterFrequencyParameter(allocator) {
    }

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
