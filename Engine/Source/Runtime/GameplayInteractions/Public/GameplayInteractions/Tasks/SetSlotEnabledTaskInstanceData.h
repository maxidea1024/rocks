#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// SetSlotEnabledTask의 instance data다.
ROCKS_STRUCT()
struct SetSlotEnabledTaskInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle targetSlot;
    // 들어갈 때의 값이다.
    ROCKS_NATIVE() bool wasEnabled = false;
    // 들어갈 때 바꾸었다.
    ROCKS_NATIVE() bool changed = false;
};

} // namespace rocks
