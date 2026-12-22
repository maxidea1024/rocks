#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Lists/TileViewWidget.h>
#include <UiFramework/Lists/TileView.h>

namespace rocks::ui {

TileViewWidget::TileViewWidget(Allocator& allocator) noexcept : ListViewWidget(allocator) {
}

Result<SharedPtr<Element>>
TileViewWidget::CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept {
    return MakeWidgetElement<TileView>(allocator, source);
}

Result<void> TileViewWidget::SetTileWidth(float width, bool stretchToFill) noexcept {
    if (!math::IsFinite(width) || width <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tileWidth_ = width;
    stretchToFill_ = stretchToFill;
    if (auto live = CachedElement()) {
        return StaticElementCast<TileView>(*live).SetTileWidth(width, stretchToFill);
    }

    return Result<void>::Success();
}

void TileViewWidget::SetWrapHorizontalNavigation(bool enabled) noexcept {
    wrapHorizontalNavigation_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<TileView>(*live).SetWrapHorizontalNavigation(enabled);
    }
}

bool TileViewWidget::SupportsMeasuredRows() const noexcept {
    return false;
}

void TileViewWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    ListViewWidget::ApplyProperties(element, report);
    StaticElementCast<TileView>(element).SetWrapHorizontalNavigation(wrapHorizontalNavigation_);
    // 직접 편집한 폭(0 이하·무한대)은 setter를 거치지 않으므로 여기서 거부된다.
    report.Check("tileWidth",
                 StaticElementCast<TileView>(element).SetTileWidth(tileWidth_, stretchToFill_));
}

} // namespace rocks::ui
