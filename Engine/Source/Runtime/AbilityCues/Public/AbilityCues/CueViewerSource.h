#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// CueViewer가 누구를 보는지다(UE EGameplayCueNotify_LocallyControlledSource —
// Docs/Design/Abilities 8.4절).
ROCKS_ENUM()
enum class CueViewerSource : uint8 {
    // 연출이 붙는 대상이다.
    Target,
    // 연출을 일으킨 Actor다.
    Instigator,
};

} // namespace rocks
