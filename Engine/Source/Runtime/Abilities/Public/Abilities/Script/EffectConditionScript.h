#pragma once

#include <Abilities/Script/EffectScript.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks로 쓰는, 효과를 적용할지 정하는 조건이다(UE UGameplayEffectCustomApplicationRequirement의
// 블루프린트 — Docs/Design/Abilities 9.7절). 효과 에셋의 ScriptEffectCondition이 고른다.
//
// 사용 예(Sparks):
//   class OnlyWeak : EffectConditionScript {
//       var Limit: float32 = 3.0;
//
//       override fn ReceiveCanApply(): Result<bool> { return Level() <= Limit; }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_ABILITIES_API EffectConditionScript : public EffectScript {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectConditionScript(Allocator& allocator) noexcept;
    ~EffectConditionScript() noexcept;

    // 적용해도 되는지다. 쌓을 때도 부른다. 답하지 못하면 적용하지 않는다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> ReceiveCanApply() noexcept;

    // 0 이상 1 미만의 난수다. 대상마다 흐름이 하나다.
    ROCKS_FUNCTION(ScriptCallable) float RandomFloat() const noexcept;
};

} // namespace rocks
