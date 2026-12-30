#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {
class CommandSet;
} // namespace rocks::ui

namespace rocks::editor {

// 등록된 명령 셋 한 줄이다(EditorCommands::SetAt). name은 등록부가 쥔 문자열이며 등록 목록이
// 바뀌기 전까지만 쓴다.
struct EditorCommandSetItem {
    StringView name{};
    const ui::CommandSet* set = nullptr;
};

} // namespace rocks::editor
