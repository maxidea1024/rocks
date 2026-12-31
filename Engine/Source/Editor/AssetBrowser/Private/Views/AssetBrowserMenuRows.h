#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

class Element;
class MenuRow;

} // namespace rocks::ui

namespace rocks::editor {

// root 아래에서 글자가 label인 첫 메뉴 줄이다(없으면 null). self-test 검사가 열린 메뉴의 줄을
// 찾는다.
//
// 사용 예:
//   ui::MenuRow* row = FindAssetBrowserMenuRow(*add->MenuContent(), "Audio");
ui::MenuRow* FindAssetBrowserMenuRow(ui::Element& root, StringView label) noexcept;

} // namespace rocks::editor
