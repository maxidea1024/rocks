#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// ModifySlotTagTask의 instance data다.
ROCKS_STRUCT()
struct ModifySlotTagTaskInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle targetSlot;
    // 들어갈 때 태그가 실제로 바뀌었다. 나올 때 그것만 되돌린다.
    ROCKS_NATIVE() bool changed = false;
};

} // namespace rocks
