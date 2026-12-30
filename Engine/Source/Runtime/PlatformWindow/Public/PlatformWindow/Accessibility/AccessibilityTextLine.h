#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 화면 줄 하나다. 자동으로 나뉜 줄도 한 줄이다(Docs/Design/UiToolkit 53.14.6절).
struct AccessibilityTextLine {
    // 글 안의 시작 위치(UTF-16)다. 줄바꿈으로 끝난 글의 마지막 빈 줄은 글의 길이다.
    uint32 begin = 0;
    // 창 client 물리 픽셀의 세로 구간이다.
    float top = 0;
    float bottom = 0;
};

} // namespace rocks::platform
