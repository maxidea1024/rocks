#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// SmartObjectEvent가 난 까닭이다(UE ESmartObjectChangeReason — Docs/Design/SmartObject 4.8절).
ROCKS_ENUM(ScriptType)
enum class SmartObjectChangeReason : uint8 {
    // 게임이 SendSlotEvent로 보냈다.
    Event,
    TagAdded,
    TagRemoved,
    SlotClaimed,
    SlotOccupied,
    SlotReleased,
    SlotEnabled,
    SlotDisabled,
    ObjectEnabled,
    ObjectDisabled,
    // SmartObjectComponent가 묶이거나 풀렸다.
    ComponentBound,
    ComponentUnbound
};

} // namespace rocks
