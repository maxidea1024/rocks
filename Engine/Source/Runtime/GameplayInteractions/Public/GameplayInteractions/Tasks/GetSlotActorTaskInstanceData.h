#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <World/Actor.h>

namespace rocks {

// GetSlotActorTask의 instance data다.
ROCKS_STRUCT()
struct GetSlotActorTaskInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle targetSlot;
    // 그 자리에서 상호작용하는 Actor다. 없으면 비었다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) WeakObjectRef<Actor> resultActor;
};

} // namespace rocks
