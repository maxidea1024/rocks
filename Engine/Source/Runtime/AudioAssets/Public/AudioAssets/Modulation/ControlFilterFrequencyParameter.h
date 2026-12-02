#pragma once

#include <AudioAssets/Modulation/ControlParameter.h>

// 제어 매개변수 — 로그 주파수 20–20000 Hz, 곱(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterFilterFrequency).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlFilterFrequencyParameter : public ControlParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlFilterFrequencyParameter(Allocator& allocator) noexcept
        : ControlParameter(allocator) {
    }

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
