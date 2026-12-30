#include <UiCore/Styles/DropTargetStyle.h>

namespace rocks::ui {

namespace {

StyleBrush MakeDropBrush(ThemeSlot slot, float opacity, float outline) noexcept {
    StyleBrush brush = StyleBrush::RoundedBox(slot, DropTargetCornerRadius, slot, outline);
    brush.opacity = opacity;
    return brush;
}

} // namespace

DropTargetStyle::DropTargetStyle() noexcept
    : candidate(MakeDropBrush(ThemeSlot::Primary, DropCandidateFillOpacity, DropCandidateOutline)),
      active(MakeDropBrush(ThemeSlot::Primary, DropActiveFillOpacity, DropActiveOutline)),
      rejected(MakeDropBrush(ThemeSlot::Error, DropRejectedFillOpacity, DropRejectedOutline)) {
}

} // namespace rocks::ui
