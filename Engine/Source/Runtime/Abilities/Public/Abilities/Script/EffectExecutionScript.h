#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/Script/EffectCalculationScript.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks {

class EffectExecutionOutput;

// Sparks로 쓰는 실행 계산이다(UE UGameplayEffectExecutionCalculation의 블루프린트 —
// Docs/Design/Abilities 9.7절). 효과 에셋의 ScriptEffectExecution이 고른다. 낸 결과는 함수가 끝난
// 뒤에 한다. 답하지 못하면 모두 버린다.
//
// 사용 예(Sparks — 공격력에서 방어력을 뺀 피해):
//   class Strike : EffectExecutionScript {
//       override fn ReceiveExecute(): Result<void> {
//           let damage = (Read("Power") ?? 0.0) - (Read("Armor") ?? 0.0);
//           AddCaptured("Health", AttributeOp.Add, -Math.Max(damage, 1.0));
//           return;
//       }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_ABILITIES_API EffectExecutionScript : public EffectCalculationScript {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectExecutionScript(Allocator& allocator) noexcept;
    ~EffectExecutionScript() noexcept;

    // 효과가 실행할 때마다 부른다. 여기서 능력 체계를 바로 바꾸는 함수는 Busy다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<void> ReceiveExecute() noexcept;

    // 대상의 수치 바탕값에 할 변경을 낸다. 낸 차례대로 한다. 대상에 그 수치가 없으면 넘긴다. 틀린
    // 수치나 유한하지 않은 크기를 내면 계산 전체가 실패한다.
    ROCKS_FUNCTION(ScriptCallable)
    void AddChange(const AttributeRef& attribute, AttributeOp op, float magnitude) noexcept;
    // 위와 같고 에셋의 captures에 적은 이름으로 수치를 고른다. 없는 이름이면 계산 전체가 실패한다.
    ROCKS_FUNCTION(ScriptCallable)
    void AddCaptured(StringView name, AttributeOp op, float magnitude) noexcept;

    // 낸 크기에 쌓인 수가 이미 들어 있다.
    ROCKS_FUNCTION(ScriptCallable) void HandleStacks() noexcept;
    // 연출을 스스로 보낸다. 이번 실행의 Executed 신호를 보내지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void HandleCues() noexcept;
    // 항목의 links를 건다.
    ROCKS_FUNCTION(ScriptCallable) void ApplyLinks() noexcept;

    // 실행하는 주기 효과다. 즉시 효과면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityEffectHandle Effect() const noexcept;
    // 0 이상 1 미만의 난수다. 대상마다 흐름이 하나다.
    ROCKS_FUNCTION(ScriptCallable) float RandomFloat() const noexcept;

private:
    EffectExecutionOutput* Output(StringView function) const noexcept;
};

} // namespace rocks
