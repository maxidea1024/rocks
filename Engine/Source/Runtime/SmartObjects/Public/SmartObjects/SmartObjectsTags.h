#pragma once

#include <Tags/NativeTag.h>

namespace rocks {

// 게임 규칙이 Smart Object를 끄는 기본 까닭이다(`SmartObject.EnabledReason.Gameplay` —
// Docs/Design/SmartObject 4.6절).
ROCKS_DECLARE_TAG(ROCKS_SMARTOBJECTS_API, SmartObjectGameplayReason);

} // namespace rocks
