#include <UiFramework/Lists/TileView.h>

namespace rocks::ui {

Result<void> TileView::SetTileWidth(float width, bool stretchToFill) noexcept {
    if (!math::IsFinite(width) || width <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (tileWidth_ != width || stretchToFill_ != stretchToFill) {
        tileWidth_ = width;
        stretchToFill_ = stretchToFill;
        InvalidateArrangement();
    }

    return Result<void>::Success();
}

uint32 TileView::Columns(float width) const noexcept {
    return static_cast<uint32>(math::Clamp(static_cast<double>(width) / tileWidth_, 1.0,
                                           static_cast<double>(NumericLimits<uint32>::Max())));
}

float TileView::ColumnWidth(float availableWidth, uint32 columns) const noexcept {
    return stretchToFill_ ? ListView::ColumnWidth(availableWidth, columns)
                          : math::Min(tileWidth_, availableWidth);
}

} // namespace rocks::ui
