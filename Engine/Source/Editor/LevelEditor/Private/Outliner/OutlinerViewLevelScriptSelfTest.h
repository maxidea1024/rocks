#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

class Element;
class MenuRow;

} // namespace rocks::ui

namespace rocks::editor {

// 고른 Actor를 레벨 스크립트에 넣는 두 항목의 글이다(self-test 언어는 영어).
inline constexpr StringView LevelScriptSelfTestReferenceRow = "Add Reference to Level Script";
inline constexpr StringView LevelScriptSelfTestEventRow = "Add Level Script Event";

// Outliner 레벨 스크립트 self-test 둘이 함께 쓴다. root 아래에서 글이 label인 메뉴 행을 찾는다(깊이
// 우선, 없거나 root가 null이면 null). 행은 메뉴가 닫힐 때까지 산다.
//
// 사용 예:
//   ui::MenuRow* row = FindLevelScriptSelfTestRow(contextMenu_->MenuContent(), "Edit Level
//   Script");
ui::MenuRow* FindLevelScriptSelfTestRow(ui::Element* root, StringView label) noexcept;

} // namespace rocks::editor
