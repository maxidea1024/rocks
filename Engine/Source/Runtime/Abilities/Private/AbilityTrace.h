#pragma once

#include <Abilities/AbilityEffectRefusal.h>

namespace rocks {

struct AbilityEffectEvent;
struct AbilityEvent;

namespace detail {

class AbilitySystemState;
class EffectSpecState;
struct AbilityGrant;

// 능력 체계의 trace 기록이다(Docs/Design/Abilities 11.1.3절). 채널이 꺼져 있으면 분기 하나다. 형의
// 등록은 AbilityTraceTypes가 한다. owner는 일이 일어난 컴포넌트다.
//
// 스레드: World의 게임 스레드 전용이다.

// 원본에게만 가는 알림은 대상의 알림과 같은 일이므로 적지 않는다.
void TraceEffect(const AbilitySystemState& owner, const AbilityEffectEvent& event) noexcept;

// spec을 owner에 적용하지 않았다. stacks는 걸려던 수다. 적용이 spec의 수를 바꾸므로 따로 받는다.
// 면역이 막은 것은 Blocked의 알림이 적으므로 여기서는 적지 않는다.
void TraceRefusedEffect(const AbilitySystemState& owner, const EffectSpecState& spec, uint32 stacks,
                        AbilityEffectRefusal refusal) noexcept;

void TraceAbility(const AbilitySystemState& owner, const AbilityEvent& event,
                  const AbilityGrant& grant) noexcept;

} // namespace detail
} // namespace rocks
