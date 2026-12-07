#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 메시지 대화상자의 범주다(UE EAppMsgCategory — Docs/Design/UiToolkit 41.3절 a3b, 값 순서도 UE와
// 같다). 아이콘과 그 색을 정한다(Warning·Error는 경고 삼각형, Success는 체크 원, Info는 정보).
enum class AppMessageCategory : uint8 {
    Warning,
    Error,
    Success,
    Info
};

} // namespace rocks::ui
