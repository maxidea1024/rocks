#pragma once

#include <UiCore/ColorRef.h>

namespace rocks::editor {

// 목록 행의 글자색이다(UE FTableRowStyle TextColor·SelectedTextColor — Foreground와
// ForegroundHover). 선택한 행은 파란 바탕이라 회색 글자가 잘 읽히지 않아 흰색으로 바꾼다. 행이
// 선택이 바뀔 때 레이블에 다시 넣는다.
//
// 사용 예(행의 SetSelected):
//   name_->SetColor(ListRowTextColor(selected_));
inline ui::ColorRef ListRowTextColor(bool selected) noexcept {
    return ui::ColorRef::FromTheme(selected ? ui::ThemeSlot::White : ui::ThemeSlot::Foreground);
}

// 행 안에서 강조색(Primary)으로 그리는 글자·아이콘의 색이다. 선택 바탕이 같은 파랑이라 선택한
// 행에서는 흰색이다.
inline ui::ColorRef ListRowAccentColor(bool selected) noexcept {
    return ui::ColorRef::FromTheme(selected ? ui::ThemeSlot::White : ui::ThemeSlot::Primary);
}

} // namespace rocks::editor
