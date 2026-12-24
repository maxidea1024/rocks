#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>

namespace rocks {

enum class MovementMode : uint8;

// 캐릭터의 이동 모드가 바뀐 것이다(WaitMovementModeTask — Docs/Design/Abilities 7.2절). 모드의
// 이름은 Gameplay/Components/CharacterMovementComponent.h에 있다.
struct MovementModeChange {
    MovementMode previous{};
    MovementMode now{};
    // Custom일 때의 부 모드다. 아니면 0이다.
    uint8 previousCustom = 0;
    uint8 nowCustom = 0;
};

} // namespace rocks
