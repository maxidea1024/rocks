#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectUserCapsule.h>

namespace rocks {

// 자리를 쓰는 동안 사용자가 차지하는 공간이다(UE FSmartObjectAnnotation_SlotUserCollision —
// Docs/Design/SmartObject 5.1절). definitionData에 넣는다. 이 공간이 막혔으면 그 자리의 모든
// 입구를 쓸 수 없다. 하나도 없으면 자리를 확인하지 않는다.
ROCKS_STRUCT(DisplayName = "User Collision")
struct SmartObjectSlotUserCollision {
    ROCKS_GENERATED_BODY()

    // 참이면 찾는 사용자의 크기를, 거짓이면 capsule을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Collision") bool useUserCapsuleSize = true;
    ROCKS_PROPERTY(Edit, Category = "Collision", EnableIf = "!useUserCapsuleSize")
    SmartObjectUserCapsule capsule;
};

} // namespace rocks
