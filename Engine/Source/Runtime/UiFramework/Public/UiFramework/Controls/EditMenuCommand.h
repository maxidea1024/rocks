#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 편집 문맥 메뉴의 명령이다(EditContextMenu).
enum class EditMenuCommand : uint8 {
    Undo,
    Cut,
    Copy,
    Paste,
    Delete,
    SelectAll
};

} // namespace rocks::ui
