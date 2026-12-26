#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>
#include <World/Pointer/PointerHitSource.h>

namespace rocks {

// 마우스나 손가락이 화면에서 가리킨 World의 자리다(Docs/Design/TouchInput.ko.md 5.5절). Actor와
// PrimitiveComponent의 pointer 이벤트 인자다. 이벤트를 발행하는 파일은
// World/Pointer/PointerHit.generated.h를 include한다.
ROCKS_STRUCT(ScriptType)
struct PointerHit {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly) PointerHitSource source = PointerHitSource::Mouse;
    // 손가락 번호다(0부터 — 마우스면 0).
    ROCKS_PROPERTY(ScriptReadOnly) uint8 finger = 0;
    // 놓음일 때, 사람이 뗀 것이 아니라 OS가 터치나 마우스 capture를 끊었거나 창이 focus를 잃었다.
    ROCKS_PROPERTY(ScriptReadOnly) bool cancelled = false;
    // 누르거나 놓은 단추의 저장 이름이다("LeftMouseButton"). 손가락과 들어옴·나감이면 비어 있다.
    ROCKS_PROPERTY() Name key;
    // 가리킨 자리다. 나감에서는 새로 가리키는 자리라, 가리키는 것이 없으면 빈 hit다.
    ROCKS_PROPERTY(ScriptReadOnly) HitResult hit;
    // 이 입력을 받은 PlayerController다.
    ROCKS_NATIVE() ObjectHandle controller;
};

} // namespace rocks
