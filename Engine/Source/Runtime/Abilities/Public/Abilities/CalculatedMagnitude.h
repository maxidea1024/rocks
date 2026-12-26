#pragma once

#include <Abilities/EffectMagnitude.h>
#include <Abilities/LeveledValue.h>
#include <Abilities/MagnitudeCalculation.h>
#include <Core/Memory/Allocator.h>
#include <CurveAssets/CurveTableRowRef.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 게임이 짠 계산으로 정해지는 크기다(UE FCustomCalculationBasedFloat —
// Docs/Design/Abilities 5.5절).
//   크기 = 계수 × (계산한 값 + 앞 더하기) + 뒤 더하기
ROCKS_CLASS(DisplayName = "Calculated")
class ROCKS_ABILITIES_API CalculatedMagnitude final : public EffectMagnitude {
    ROCKS_GENERATED_BODY()

public:
    explicit CalculatedMagnitude(Allocator& allocator) noexcept : EffectMagnitude(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Calculation") ObjectRef<MagnitudeCalculation> calculation;

    ROCKS_PROPERTY(Edit, Category = "Formula") LeveledValue coefficient { 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Formula") LeveledValue preAdd;
    ROCKS_PROPERTY(Edit, Category = "Formula") LeveledValue postAdd;
    // 위의 식이 낸 값을 이 행에서 찾은 값으로 바꾼다. 비면 그대로 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Formula") CurveTableRowRef finalCurve;
};

} // namespace rocks
