#pragma once

#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <SmartObjects/SmartObjectChangeReason.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <Tags/Tag.h>

namespace rocks {

// Smart Object에서 일어난 일 하나다(UE FSmartObjectEventData — Docs/Design/SmartObject 4.8절).
// SmartObjectSubsystem::Subscribe와 SmartObjectComponent의 event가 준다. 까닭마다 무엇이 드는지는
// 4.8절의 표에 있다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectEvent {
    ROCKS_GENERATED_BODY()

    // Object와 Tag는 Sparks에서 쓸 수 없는 이름이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly, ScriptName = "SmartObject")
    SmartObjectHandle object;
    // 자리의 일이 아니면 빈 값이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) SmartObjectSlotHandle slot;
    ROCKS_PROPERTY(Transient, ScriptReadOnly)
    SmartObjectChangeReason reason = SmartObjectChangeReason::Event;
    // Event면 보낸 태그, TagAdded·TagRemoved면 그 태그다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly, ScriptName = "EventTag") tags::Tag tag;
    // 예약의 사용자 값이거나 Event로 보낸 값이다. 없으면 nullptr이다. 받는 동안만 유효하다.
    ROCKS_NATIVE() const InstancedStruct<>* payload = nullptr;
};

} // namespace rocks
