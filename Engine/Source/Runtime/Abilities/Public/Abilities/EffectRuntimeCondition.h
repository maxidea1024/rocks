#pragma once

#include <Base/Types.h>

namespace rocks {

class EffectRuleContext;

// EffectCondition의 실행 객체다(Docs/Design/Abilities 5.2절). 효과의 사본이 갖고, 만든 뒤에는
// 바뀌지 않는다.
//
// 스레드: 대상 World의 게임 스레드에서 부른다.
class ROCKS_ABILITIES_API EffectRuntimeCondition {
public:
    EffectRuntimeCondition(const EffectRuntimeCondition&) = delete;
    EffectRuntimeCondition& operator=(const EffectRuntimeCondition&) = delete;
    virtual ~EffectRuntimeCondition();

    // 적용해도 되는지다. 쌓을 때도 부른다.
    virtual bool IsMet(EffectRuleContext& context) const noexcept = 0;

protected:
    EffectRuntimeCondition() noexcept = default;
};

} // namespace rocks
