#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct AbilityEventData;
class World;

// target의 능력 체계에 이벤트를 보낸다(UE SendGameplayEventToActor — Docs/Design/Abilities 6.6절).
// target은 Actor나 AbilitySystemComponent다. 반환과 오류는 AbilitySystemComponent::SendEvent와
// 같고, 능력 체계가 없는 대상이면 NotFound다.
//
// 사용 예:
//   (void)SendAbilityEvent(world, victim, {.tag = HitTag.Id(), .instigator = attacker});
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_ABILITIES_API Result<uint32> SendAbilityEvent(World& world, ObjectHandle target,
                                                    const AbilityEventData& event) noexcept;

} // namespace rocks
