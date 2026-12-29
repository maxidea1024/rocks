#pragma once

#include <Localization/Text.h>

namespace rocks::editor {

// 노드 툴팁의 글 한 줄이다(GraphNodeToolTip::lines).
struct GraphNodeToolTipLine {
    Text text;
    // 고쳐야 할 것을 알리는 줄이다. 경고 색으로 보인다.
    bool isWarning = false;
};

} // namespace rocks::editor
