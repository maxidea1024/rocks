#pragma once

#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// 찾기가 객체나 자리를 거른 까닭 하나다(UE의 DebugRejections — Docs/Design/SmartObject 4.7절).
// Release 구성에서는 적지 않는다.
struct SmartObjectRejection {
    enum class Reason : uint8 {
        // 객체 전체를 걸렀다. slot.slot은 뜻이 없다.
        ObjectDisabled,
        Predicate,
        // 요청에 맞는 자리가 정의에 하나도 없다(사용자 태그·활동 태그·행동).
        Definition,
        ObjectConditions,
        // 자리 하나를 걸렀다.
        SlotDefinition,
        SlotDisabled,
        SlotClaimed,
        SlotConditions
    };

    SmartObjectSlotHandle slot;
    Reason reason = Reason::ObjectDisabled;
};

} // namespace rocks
