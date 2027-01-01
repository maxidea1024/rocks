#pragma once

#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 시스템 슬롯 하나의 설명이다(PlumeEmitterSlot — 이름은 이름 pool로 바꾼다).
// AssignPlumeEmitterSlots(PlumeSystemAssembly.h)가 받는다. name은 호출 동안만 빌린다.
struct PlumeEmitterSlotSpec {
    Guid id;
    StringView name;
    ObjectHandle emitter;
    Guid emitterVersion;
};

} // namespace rocks
