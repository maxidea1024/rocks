#pragma once

#include <UiScreens/TouchControlsDiagnosticKind.h>

namespace rocks::ui {

// 터치 조작 에셋의 진단 하나다(TouchControlsAsset::Diagnose).
struct TouchControlsDiagnostic {
    TouchControlsDiagnosticKind kind = TouchControlsDiagnosticKind::UnknownKey;
    // controls의 원소 번호다.
    uint32 control = 0;
    // 참이면 altKey, 거짓이면 mainKey 이야기다(키 진단만).
    bool altKey = false;
};

} // namespace rocks::ui
