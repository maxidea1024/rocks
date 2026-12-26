#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// 상호작용하는 동안 자리에 두는 값이다(UE FGameplayInteractionSlotUserData —
// Docs/Design/SmartObject 6.2절). 다른 자리의 tree가 GetSlotActorTask로 상대를 찾는다.
//
// 사용 예:
//   (void)objects.ReadSlotData<InteractionSlotUser>(slot, [&](const auto& user) noexcept {
//       partner = user.actor.Handle();
//   });
ROCKS_STRUCT(ScriptType)
struct InteractionSlotUser {
    ROCKS_GENERATED_BODY()

    // 상호작용이 끝났으면 비었다.
    ROCKS_PROPERTY(Transient) WeakObjectRef<Actor> actor;
};

} // namespace rocks
