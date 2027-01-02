#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Gameplay/PlayerController.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <ScreenCanvasBase/ScreenHitEventKind.h>
#include <World/Pointer/PointerHitSource.h>

namespace rocks {

// 눌림 영역의 사건이다(ScreenCanvasComponent::ReceiveHitArea). C++는 ScreenHitEvent를 쓴다.
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenAreaHit {
    ROCKS_GENERATED_BODY()

    explicit ScreenAreaHit(Allocator& allocator) noexcept : name(allocator), button(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly)
    ScreenHitEventKind kind = ScreenHitEventKind::Pressed;
    // AddHitArea에 준 이름이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) String name;
    // 이 입력을 낸 플레이어다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<PlayerController> controller;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) PointerHitSource source = PointerHitSource::Mouse;
    // 손가락 번호다(0부터 — 마우스면 0).
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint8 finger = 0;
    // 누르거나 놓은 단추의 저장 이름이다("LeftMouseButton"). 손가락과 들어옴·나감이면 비어 있다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) String button;
    // 포인터의 자리(픽셀)다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec2 position {};
    // Released면 영역 안에서 놓았는지다. 단추처럼 쓰려면 참일 때만 동작한다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool inside = false;
    // Released일 때, 사람이 놓은 것이 아니다: 창이 포인터를 잃었거나, 영역이 없어졌거나, 화면이
    // 가려졌다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool cancelled = false;
};

} // namespace rocks
