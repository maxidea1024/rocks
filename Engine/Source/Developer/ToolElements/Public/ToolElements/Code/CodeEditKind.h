#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 되돌리기 칸을 합치는 방법이다(Docs/Design/UiToolkit 53.13.3절).
enum class CodeEditKind : uint8 {
    // 늘 새 칸이다(붙여 넣기·들여쓰기·모두 바꾸기).
    Separate,
    // 이어서 친 글자는 앞 칸에 합친다. 공백 뒤에 새 단어가 시작되면 새 칸이다.
    Typing,
    // 이어서 지운 글자는 앞 칸에 합친다(Backspace·Delete를 누르고 있을 때).
    Erasing
};

} // namespace rocks::ui
