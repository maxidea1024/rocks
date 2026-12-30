#pragma once

#include <UiScreens/InputIconDiagnosticKind.h>

namespace rocks::ui {

// 아이콘 자료 진단 하나다(InputIconSet::Diagnose). keySet이 참이면 index는 keySetIcons, 거짓이면
// keyIcons의 원소 번호다(GamepadNameOnNonGamepad는 index 0·keySet 거짓). keyIndex는 key 묶음 안의
// key 번호다(UnknownKey·DuplicateKey만 — 그 밖은 0).
struct InputIconDiagnostic {
    InputIconDiagnosticKind kind = InputIconDiagnosticKind::MissingImage;
    bool keySet = false;
    uint32 index = 0;
    uint32 keyIndex = 0;
};

} // namespace rocks::ui
