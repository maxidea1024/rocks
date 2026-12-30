#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 툴바 종류다(Docs/Design/UiToolkit 32.4절 — UE FToolBarBuilder·FSlimHorizontalToolBarBuilder).
// Normal은 큰 아이콘(40) 아래 글자를 두고 버튼이 초점을 받는다. Slim은 작은 아이콘(20) 옆에 글자를
// 두고 버튼이 초점을 받지 않는다(UE 생성자 값 — MultiBoxBuilder.h 559–567·773–781행).
enum class ToolBarKind : uint8 {
    Normal,
    Slim
};

} // namespace rocks::ui
