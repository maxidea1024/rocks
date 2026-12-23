#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 컴포넌트 더하기 목록에 보이는 줄 하나다: 묶음 제목이거나 항목이다. 제목이면 entry는 그 묶음의 첫
// 항목이다.
struct ComponentPickerLine {
    uint32 entry = 0;
    bool heading = false;
};

} // namespace rocks::editor
