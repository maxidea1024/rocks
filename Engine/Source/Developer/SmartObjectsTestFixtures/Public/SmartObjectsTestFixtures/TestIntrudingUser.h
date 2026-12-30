#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <World/Actor.h>

namespace rocks::smart_object_fixture {

// 문맥의 Persistent data와 이름과 형식이 같은 멤버를 가진 사용자다. 찾는 객체의 값을 덮으면 안
// 된다.
ROCKS_STRUCT()
struct TestIntrudingUser {
    ROCKS_GENERATED_BODY()

    // 어떤 객체나 담을 수 있어 문맥의 클래스와 다를 수 있다.
    ROCKS_PROPERTY() WeakObjectRef<Object> userActor;
    ROCKS_PROPERTY() WeakObjectRef<Actor> smartObjectActor;
    ROCKS_PROPERTY() SmartObjectHandle smartObjectHandle;
    ROCKS_PROPERTY() SmartObjectSlotHandle slotHandle;
};

} // namespace rocks::smart_object_fixture
