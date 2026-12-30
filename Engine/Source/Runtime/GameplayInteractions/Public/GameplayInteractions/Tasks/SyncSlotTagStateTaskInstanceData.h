#pragma once

#include <Core/Delegate.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// SyncSlotTagStateTask의 instance data다.
ROCKS_STRUCT()
struct SyncSlotTagStateTaskInstanceData {
    ROCKS_GENERATED_BODY()

    // 지켜볼 자리다.
    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle targetSlot;
    // 듣고 있는 자리다. 듣지 않으면 비었다.
    ROCKS_NATIVE() SmartObjectSlotHandle listenedSlot;
    ROCKS_NATIVE() DelegateHandle subscription;
    // 중단을 이미 알렸다.
    ROCKS_NATIVE() bool breakSignalled = false;
};

} // namespace rocks
