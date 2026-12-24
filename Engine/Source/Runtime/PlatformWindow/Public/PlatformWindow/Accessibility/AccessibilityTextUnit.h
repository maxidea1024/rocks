#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 판독기가 글을 읽고 움직이는 단위다(Docs/Design/UiToolkit 53.14.6절). 작은 것부터다.
enum class AccessibilityTextUnit : uint8 {
    Character,
    // 단어와 그 뒤의 공백이다.
    Word,
    // 화면 줄이다.
    Line,
    // 줄바꿈까지다.
    Paragraph,
    Document
};

} // namespace rocks::platform
