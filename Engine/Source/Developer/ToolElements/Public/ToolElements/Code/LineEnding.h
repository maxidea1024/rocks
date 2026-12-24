#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 문서를 내보낼 때 쓰는 줄 끝이다(Docs/Design/UiToolkit 53.13.3절). 문서 안에서는 늘 \n 하나다.
enum class LineEnding : uint8 {
    Lf,
    CrLf,
    Cr
};

} // namespace rocks::ui
