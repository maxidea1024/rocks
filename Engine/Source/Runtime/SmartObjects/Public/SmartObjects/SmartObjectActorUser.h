#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Actor인 사용자의 값이다(UE FSmartObjectActorUserData — Docs/Design/SmartObject 4.4절). 예약의
// 사용자 값으로 넣으면 event를 받는 쪽이 상대 Actor를 안다. 선택 조건의 문맥 data `UserActor`에도
// 들어간다. 게임이 더 많은 값을 넘기려면 이것을 파생하거나 같은 이름의 멤버를 가진 struct를 만든다.
//
// 사용 예:
//   InstancedStruct<> user;
//   (void)user.Emplace<SmartObjectActorUser>(types, allocator);
//   user.Get<SmartObjectActorUser>()->userActor = WeakObjectRef<Actor>(npc);
ROCKS_STRUCT(ScriptType)
struct SmartObjectActorUser {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Transient) WeakObjectRef<Actor> userActor;
};

} // namespace rocks
