#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 편집 칸의 화면 줄 하나다. 자동으로 나뉜 줄도 한 줄이다(Docs/Design/UiToolkit 53.14.6절).
struct AccessibleTextLine {
    // 글 안의 시작 위치(UTF-16)다.
    uint32 begin = 0;
    // 창 좌표의 세로 구간이다.
    float top = 0;
    float bottom = 0;
};

} // namespace rocks::ui
