#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// SendSlotEventTask의 instance data다.
ROCKS_STRUCT()
struct SendSlotEventTaskInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle targetSlot;
};

} // namespace rocks
