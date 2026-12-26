#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// FindSlotTask의 instance data다.
ROCKS_STRUCT()
struct FindSlotTaskInstanceData {
    ROCKS_GENERATED_BODY()

    // 찾기를 시작하는 자리다.
    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle referenceSlot;
    // 찾은 자리다. 없으면 빈 값이다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) SmartObjectSlotHandle resultSlot;
};

} // namespace rocks
