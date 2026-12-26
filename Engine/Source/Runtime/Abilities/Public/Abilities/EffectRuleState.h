#pragma once

#include <Base/Types.h>

namespace rocks {

// 붙은 효과 하나에서 규칙 하나가 갖는 상태다(Docs/Design/Abilities 5.1절). 규칙의 실행 객체는
// 사본을 쓰는 모든 대상이 함께 쓰므로, 대상마다 다른 값은 여기서 파생한 클래스에 둔다. 효과가
// 떨어지면 없어진다.
class ROCKS_ABILITIES_API EffectRuleState {
public:
    EffectRuleState(const EffectRuleState&) = delete;
    EffectRuleState& operator=(const EffectRuleState&) = delete;
    virtual ~EffectRuleState();

protected:
    EffectRuleState() noexcept = default;
};

} // namespace rocks
