#include <UiCore/PaintList.h>
#include <ToolElements/Drawers/DrawerResizeBand.h>

namespace rocks::ui {

DrawerResizeBand::DrawerResizeBand(Allocator& allocator, const StyleBrush& highlight) noexcept
    : Element(allocator), highlight_(highlight) {
}

void DrawerResizeBand::SetResizing(bool resizing) noexcept {
    if (resizing_ != resizing) {
        resizing_ = resizing;
        InvalidatePaint();
    }
}

bool DrawerResizeBand::IsHighlighted() const noexcept {
    return hovered_ || resizing_;
}

void DrawerResizeBand::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    hovered_ = true;
    InvalidatePaint();
}

void DrawerResizeBand::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    hovered_ = false;
    InvalidatePaint();
}

Result<void> DrawerResizeBand::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!IsHighlighted() || highlight_.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), highlight_.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
