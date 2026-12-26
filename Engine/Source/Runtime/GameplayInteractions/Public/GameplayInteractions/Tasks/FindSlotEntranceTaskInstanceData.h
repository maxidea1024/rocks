#pragma once

#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks {

// FindSlotEntranceTask의 instance data다.
ROCKS_STRUCT()
struct FindSlotEntranceTaskInstanceData {
    ROCKS_GENERATED_BODY()

    explicit FindSlotEntranceTaskInstanceData(Allocator& allocator) noexcept
        : entranceTags(allocator) {
    }

    // 입구를 쓸 Actor다.
    ROCKS_PROPERTY(Edit, Category = "Context", BindContext) WeakObjectRef<Actor> actor;
    // 입구를 찾을 자리다.
    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle referenceSlot;
    // 찾은 입구의 위치와 방향이다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) Transform entranceTransform;
    // 그 입구에 적힌 태그다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) tags::TagSet entranceTags;
    // 그 입구다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) SmartObjectEntranceHandle entranceHandle;
};

} // namespace rocks
