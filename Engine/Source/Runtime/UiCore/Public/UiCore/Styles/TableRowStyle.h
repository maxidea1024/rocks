#pragma once

#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 목록 행 스타일이다(UE FTableRowStyle — Docs/Design/UiToolkit 23.2·53.16절). 목록(ListView)의
// "TableView.Row"·"SimpleTableView.Row"와 콤보 펼침 목록의 "ComboBox.Row"가 쓴다: 짝·홀 행 바탕과
// 올림 바탕, 선택한 행 바탕(active는 목록에 초점이 있을 때, inactive는 없을 때), 초점 선택 외곽선,
// 글자색. 놓기 표시는 DropHint가 맡으므로 여기에 없다.
struct TableRowStyle {
    StyleBrush evenRow{};
    StyleBrush evenRowHovered{};
    StyleBrush oddRow{};
    StyleBrush oddRowHovered{};
    StyleBrush active{};
    StyleBrush activeHovered{};
    StyleBrush inactive{};
    StyleBrush inactiveHovered{};
    // 고른 항목의 조상 행이다(UE ActiveHighlightedBrush —
    // TreeView::SetHighlightsSelectionAncestors).
    StyleBrush highlighted{};
    StyleBrush selectorFocused{};
    ColorRef text{ColorSource::Foreground};
    ColorRef selectedText{ColorSource::Foreground};
    bool operator==(const TableRowStyle&) const noexcept = default;
};

} // namespace rocks::ui
