#include "ComboRow.h"

#include <UiFramework/Controls/ComboBox.h>

namespace rocks::ui {

ComboRow::ComboRow(Allocator& allocator, const ComboBox& owner, int32 index) noexcept
    : Button(allocator), owner_(owner), index_(index) {
    // 행은 Tab 정지가 아니다 — 콤보가 방향키로 강조를 옮긴다(UE SComboBox 목록).
    SetFocusable(false);
}

Result<void> ComboRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (auto painted = Button::OnPaint(list, layer); !painted) {
        return painted;
    }

    // 올린 행은 채움이 이미 알려 준다.
    const StyleBrush& outline = owner_.GetRowStyle().selectorFocused;
    if (owner_.HighlightedIndex() != index_ || IsHovered() || outline.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), outline.Resolve(list.Theme(), list.ColorContext()),
                            CurrentColor(), layer);
}

} // namespace rocks::ui
