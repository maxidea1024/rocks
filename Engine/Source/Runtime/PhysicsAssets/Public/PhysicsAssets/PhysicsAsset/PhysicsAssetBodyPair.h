#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 충돌을 끈 body 쌍이다(UE FRigidBodyIndexPair — CollisionDisableTable의 키). first < second인 body
// 번호이고, 목록은 (first, second) 사전 순이다(Docs/Design/PhysicsModule 9.3절 검증).
ROCKS_STRUCT()
struct PhysicsAssetBodyPair {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 first = 0;
    ROCKS_PROPERTY() int32 second = 0;
};

} // namespace rocks
