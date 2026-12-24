#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 편집 칸의 글자 하나다. caret이 그 안에 서지 않는 묶음이다(Docs/Design/UiToolkit 53.14.6절).
struct AccessibleTextCharacter {
    // 글 안의 시작 위치(UTF-16)다.
    uint32 begin = 0;
    // 창 좌표의 가로 구간이다. 줄바꿈 글자는 폭이 0이다.
    float left = 0;
    float right = 0;
};

} // namespace rocks::ui
