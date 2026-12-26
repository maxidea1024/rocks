#pragma once

#include <Abilities/AbilityEffectRemoval.h>
#include <Abilities/EffectRuleState.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class EffectRuleContext;

// 게임이 만든 규칙의 실행 객체다(Docs/Design/Abilities 5.1절). 효과의 사본이 갖고, 사본을 쓰는 모든
// 대상이 함께 쓴다. 그래서 만든 뒤에는 바뀌지 않는다. 대상마다 다른 값은 CreateState가 만든 상태에
// 둔다. 함수는 모두 고쳐 쓰지 않으면 아무 일도 하지 않는다.
//
// 붙은 효과는 붙을 때의 사본에 있던 규칙을 떨어질 때까지 쓴다. 에셋을 고쳐 다시 읽은 효과가 쌓이면
// CanApply만 새 사본의 규칙에 묻는다.
//
// CreateState를 뺀 어느 함수에서든 효과를 적용하고 지워도 된다. 이 효과를 지우면 남은 함수는
// OnRemoved만 부른다.
//
// 스레드: 대상 World의 게임 스레드에서 부른다.
class ROCKS_ABILITIES_API EffectRuntimeRule {
public:
    EffectRuntimeRule(const EffectRuntimeRule&) = delete;
    EffectRuntimeRule& operator=(const EffectRuntimeRule&) = delete;
    virtual ~EffectRuntimeRule();

    // 효과가 붙을 때 그 효과만의 상태를 만든다. 비면 상태가 없다. 오류면 효과도 붙지 않는다. 상태를
    // 만드는 일만 한다. 즉시 효과에는 부르지 않는다.
    virtual Result<UniquePtr<EffectRuleState>> CreateState(Allocator& allocator) const noexcept;

    // 적용하기 전이다. 거짓이면 AbilityEffectRefusal::Rule로 거절한다. 쌓을 때도 부른다.
    virtual bool CanApply(EffectRuleContext& context) const noexcept;

    // 적용이 끝났다. 즉시 효과와 쌓기도 부른다. 주기 효과의 첫 실행보다 먼저다.
    virtual void OnApplied(EffectRuleContext& context) const noexcept;

    // 즉시 효과나 주기 효과가 한 번 실행했다.
    virtual void OnExecuted(EffectRuleContext& context) const noexcept;

    // 새로 붙었다. 효과는 아직 억제되어 있다. 거짓이면 억제된 채로 두고, 나중에
    // EffectRuleContext::SetInhibited로 푼다. 이 함수 안에서 SetInhibited로 정한 것은 반환값이
    // 덮는다.
    virtual bool OnAttached(EffectRuleContext& context) const noexcept;

    // 억제가 걸리거나 풀렸다. 붙을 때 처음 풀리는 것도 OnApplied보다 먼저 알린다. 억제된 채
    // 붙었으면 풀릴 때 처음 부른다. 같은 값을 거듭 알리지 않는다.
    virtual void OnInhibitionChanged(EffectRuleContext& context, bool inhibited) const noexcept;

    // 효과가 떨어졌다. OnAttached를 불렀던 규칙만 듣는다.
    virtual void OnRemoved(EffectRuleContext& context, AbilityEffectRemoval reason) const noexcept;

protected:
    EffectRuntimeRule() noexcept = default;
};

} // namespace rocks
