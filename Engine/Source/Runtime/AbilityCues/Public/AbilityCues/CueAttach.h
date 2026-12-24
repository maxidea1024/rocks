#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 연출을 놓은 뒤 어떻게 하는지다(UE EGameplayCueNotify_AttachPolicy — Docs/Design/Abilities
// 8.4절).
ROCKS_ENUM()
enum class CueAttach : uint8 {
    // 그 자리에 둔다.
    None,
    // 대상을 따라간다.
    Target,
};

} // namespace rocks
