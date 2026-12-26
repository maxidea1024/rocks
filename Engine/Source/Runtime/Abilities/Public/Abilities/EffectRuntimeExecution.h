#pragma once

#include <Core/Result.h>

namespace rocks {

class EffectExecutionContext;
class EffectExecutionOutput;

// EffectExecution의 실행 객체다(Docs/Design/Abilities 5.6절). 효과의 사본이 갖고, 사본을 쓰는 모든
// 대상이 함께 쓴다. 만든 뒤에는 바뀌지 않는다.
//
// 사용 예:
//   Result<void> DamageRuntime::Execute(const EffectExecutionContext& context,
//                                       EffectExecutionOutput& output) const noexcept {
//       const float power = context.Read(power_).ValueOr(0.0f);
//       const float armor = context.Read(armor_).ValueOr(0.0f);
//       output.Add(health_, AttributeOp::Add, -math::Max(power - armor, 1.0f));
//       return Result<void>::Success();
//   }
//
// 스레드: 대상 World의 게임 스레드에서 부른다.
class ROCKS_ABILITIES_API EffectRuntimeExecution {
public:
    EffectRuntimeExecution(const EffectRuntimeExecution&) = delete;
    EffectRuntimeExecution& operator=(const EffectRuntimeExecution&) = delete;
    virtual ~EffectRuntimeExecution();

    // 효과가 실행할 때마다 부른다. 결과는 output에 낸다. 여기서 수치나 효과를 바로 바꾸려 하면
    // Busy다. 오류면 낸 것을 모두 버리고 Error를 남긴다.
    virtual Result<void> Execute(const EffectExecutionContext& context,
                                 EffectExecutionOutput& output) const noexcept = 0;

protected:
    EffectRuntimeExecution() noexcept = default;
};

} // namespace rocks
