#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 열 하나의 배치 결과다(머리 로컬 x·폭 — 행이 같은 자리에 칸을 둔다, 26.5절). 숨긴 열은 visible이
// 거짓이고 폭 0이다.
struct HeaderColumnLayout {
    float x = 0.0f;
    float width = 0.0f;
    bool visible = false;
};

} // namespace rocks::ui
