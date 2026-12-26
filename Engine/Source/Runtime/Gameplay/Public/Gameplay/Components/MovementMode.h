#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 캐릭터 이동 모드다(UE EMovementMode — Docs/Design/EngineRuntime 35.4절).
ROCKS_ENUM(ScriptType)
enum class MovementMode : uint8 {
    // 움직이지 않는다(속도·힘을 버린다).
    None,
    // 걸을 수 있는 바닥 위에서 걷는다.
    Walking,
    // 내비게이션 메시 위 걷기다(내비 CR30 전에는 Walking으로 바뀐다).
    NavWalking,
    // 중력으로 떨어진다(점프 포함).
    Falling,
    // 물 안에서 헤엄친다(CM13c).
    Swimming,
    // 중력 없이 난다.
    Flying,
    // 파생이 PhysCustom으로 정의한다(customMovementMode가 부 모드다).
    Custom
};

} // namespace rocks
