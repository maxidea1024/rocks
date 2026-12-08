#pragma once

#include <AudioAssets/Modulation/ControlParameter.h>

// 제어 매개변수 — 양극 단위, A + B − 0.5, 기본 n 0.5(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterBipolar).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlBipolarParameter final : public ControlParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlBipolarParameter(Allocator& allocator) noexcept : ControlParameter(allocator) {
        defaultNormalized = 0.5f;
    }

    // 단위 폭 R(≥ 1e−8 — UE UnitRange, u = R·n − R/2)이다.
    ROCKS_PROPERTY(Edit, Category = "General", Min = 0.00000001) float unitRange = 2.0f;

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
