#pragma once

#include <Base/Types.h>
#include <Gameplay/Components/MovementMode.h>
#include <Meta/Annotations.h>

namespace rocks {

// 캐릭터의 이동 모드가 바뀐 것이다(WaitMovementModeTask — Docs/Design/Abilities 7.2절).
ROCKS_STRUCT(ScriptType)
struct MovementModeChange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Transient, ScriptReadOnly) MovementMode previous = MovementMode::None;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) MovementMode now = MovementMode::None;
    // Custom일 때의 부 모드다. 아니면 0이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint8 previousCustom = 0;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint8 nowCustom = 0;
};

} // namespace rocks
