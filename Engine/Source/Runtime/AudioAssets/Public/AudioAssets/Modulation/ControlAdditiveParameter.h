#pragma once

#include <AudioAssets/Modulation/ControlParameter.h>

// 제어 매개변수 — 선형 단위 범위, 합, 기본 n 0(Docs/Design/AudioSystem 3.53.2절, UE
// USoundModulationParameterAdditive).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlAdditiveParameter final : public ControlParameter {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlAdditiveParameter(Allocator& allocator) noexcept : ControlParameter(allocator) {
        defaultNormalized = 0.0f;
    }

    // 단위 범위(둘 다 ≥ 0 — UE UnitMin·UnitMax)다.
    ROCKS_PROPERTY(Edit, Category = "General", Min = 0) float unitMin = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "General", Min = 0) float unitMax = 1.0f;

    audio::ControlParameterValues Values() const noexcept override;
};

} // namespace rocks
