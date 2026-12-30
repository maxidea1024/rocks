#pragma once

#include <AudioAssets/Modulation/ControlParameter.h>

// 제어 매개변수 — 선형 단위 범위, 곱(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterScaled).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlScaledParameter final : public ControlParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlScaledParameter(Allocator& allocator) noexcept : ControlParameter(allocator) {
    }

    // 단위 범위다(UE UnitMin·UnitMax — lerp(min, max, n)).
    ROCKS_PROPERTY(Edit, Category = "General") float unitMin = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "General") float unitMax = 1.0f;

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
