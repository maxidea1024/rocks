#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRow.h"

#include <Base/Types.h>

namespace rocks::editor {

// 줄 하나에 쓸 값이다.
struct MaterialInstanceRowEdit {
    // MaterialInstanceEditing::Rows의 번호다.
    usize row = 0;
    MaterialInstanceRowValue value;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
