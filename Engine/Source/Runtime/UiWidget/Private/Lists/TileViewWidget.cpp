#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Lists/TileViewWidget.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Lists/TileView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTileViewWidget{"UiWidget.TileView"};

} // namespace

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

void TileViewWidget::ApplyProperties(Element& element) noexcept {
    ListViewWidget::ApplyProperties(element);
    // 속성 값은 SetTileWidth가 이미 검사했다 — 실패하면 계약 위반이라 원인을 남긴다.
    if (auto set = StaticElementCast<TileView>(element).SetTileWidth(tileWidth_, stretchToFill_);
        !set) {
        Log::Warning(LogTileViewWidget, "The tile width could not be applied: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::ui
