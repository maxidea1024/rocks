#pragma once

#include <Abilities/EffectMagnitude.h>
#include <Abilities/LeveledValue.h>

namespace rocks {

// 레벨만으로 정해지는 크기다(UE EGameplayEffectMagnitudeCalculation::ScalableFloat —
// Docs/Design/Abilities 3.3절). 예: 레벨마다 5씩 오르는 피해.
ROCKS_CLASS(DisplayName = "Leveled")
class ROCKS_ABILITIES_API LeveledMagnitude final : public EffectMagnitude {
    ROCKS_GENERATED_BODY()

public:
    explicit LeveledMagnitude(Allocator& allocator) noexcept : EffectMagnitude(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Magnitude") LeveledValue magnitude;
};

} // namespace rocks
