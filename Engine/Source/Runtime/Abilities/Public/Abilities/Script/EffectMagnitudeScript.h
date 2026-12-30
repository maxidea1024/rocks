#pragma once

#include <Abilities/Script/EffectCalculationScript.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks로 쓰는 크기 계산이다(UE UGameplayModMagnitudeCalculation의 블루프린트 —
// Docs/Design/Abilities 9.7절). 효과 에셋의 ScriptMagnitudeCalculation이 고른다.
//
// 사용 예(Sparks — 잃은 체력만큼 세지는 크기):
//   class Desperate : EffectMagnitudeScript {
//       var Full: float32 = 100.0;
//
//       override fn ReceiveCalculate(): Result<float32> {
//           return Full - (Read("Health") ?? Full);
//       }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_ABILITIES_API EffectMagnitudeScript : public EffectCalculationScript {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectMagnitudeScript(Allocator& allocator) noexcept;
    ~EffectMagnitudeScript() noexcept;

    // 크기다. 한 적용에서 여러 번 부르므로 같은 것을 읽으면 같은 답을 한다. const라 아무것도 바꾸지
    // 못한다. 답하지 못하거나 유한하지 않으면 적용을 거절하고, 붙은 효과는 앞의 크기를 지킨다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<float> ReceiveCalculate() const noexcept;
};

} // namespace rocks
