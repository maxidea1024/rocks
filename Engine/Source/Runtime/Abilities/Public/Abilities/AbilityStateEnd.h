#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 능력의 이름 붙은 상태가 끝난 까닭이다(Docs/Design/Abilities 7.2절).
ROCKS_ENUM(ScriptType)
enum class AbilityStateEnd : uint8 {
    // EndState로 끝냈거나, 다음 상태가 시작했거나, 능력이 스스로 끝났다.
    Ended,
    // 능력이 취소되었다.
    Interrupted,
};

} // namespace rocks
