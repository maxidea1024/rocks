#pragma once

#include <UiCore/ColorRef.h>

namespace rocks::editor {

// 목록 행 안에서 강조색(Primary)으로 그리는 글자·아이콘의 색이다. 선택 바탕이 같은 파랑이라
// 선택한 행에서는 흰색이다. 강조하지 않는 글자는 색을 정하지 않는다 — 목록이 물려준 색을
// 따른다(Docs/Design/UiToolkit 53.16절).
//
// 사용 예(행의 SetSelected):
//   location_->SetColor(ListRowAccentColor(selected_));
inline ui::ColorRef ListRowAccentColor(bool selected) noexcept {
    return ui::ColorRef::FromTheme(selected ? ui::ThemeSlot::White : ui::ThemeSlot::Primary);
}

} // namespace rocks::editor
