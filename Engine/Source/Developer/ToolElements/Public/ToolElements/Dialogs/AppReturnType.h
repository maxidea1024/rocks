#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 메시지 대화상자의 결과다(UE EAppReturnType — Docs/Design/UiToolkit 41.3절 a3b, 값 순서도 UE와
// 같다). Escape·창 닫기는 Cancel이다.
enum class AppReturnType : uint8 {
    No,
    Yes,
    YesAll,
    NoAll,
    Cancel,
    Ok,
    Retry,
    Continue
};

} // namespace rocks::ui
