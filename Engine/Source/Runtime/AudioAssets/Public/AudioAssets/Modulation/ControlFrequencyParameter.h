#pragma once

#include <AudioAssets/Modulation/ControlParameter.h>

// 제어 매개변수 — 로그 주파수(범위 편집), 곱(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterFrequency).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlFrequencyParameter final : public ControlParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlFrequencyParameter(Allocator& allocator) noexcept
        : ControlParameter(allocator) {
    }

    // 로그 주파수 범위(Hz, 0 < unitMin < unitMax — UE UnitMin·UnitMax)다.
    ROCKS_PROPERTY(Edit, Category = "General", Min = 0, ExclusiveMin, Units = "Hertz")
    float unitMin = audio::ControlMinFilterFrequency;
    ROCKS_PROPERTY(Edit, Category = "General", Min = 0, ExclusiveMin, Units = "Hertz")
    float unitMax = audio::ControlMaxFilterFrequency;

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
