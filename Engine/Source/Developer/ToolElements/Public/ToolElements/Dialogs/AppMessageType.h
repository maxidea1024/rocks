#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 메시지 대화상자의 표준 단추 묶음이다(UE EAppMsgType — Docs/Design/UiToolkit 41.3절 a3b, 값 순서도
// UE와 같다). 단추와 결과 값은 MessageDialog 주석을 본다.
enum class AppMessageType : uint8 {
    Ok,
    YesNo,
    OkCancel,
    YesNoCancel,
    CancelRetryContinue,
    YesNoYesAllNoAll,
    YesNoYesAllNoAllCancel,
    YesNoYesAll
};

} // namespace rocks::ui
