#include "BrowserAssetSource.h"

#include "BrowserAssetRow.h"
#include "BrowserView.h"

namespace rocks::ui::gallery {

BrowserAssetSource::BrowserAssetSource(BrowserView& view, GalleryContext& context,
                                       SharedPtr<TextShaper> shaper, BrowserViewMode mode) noexcept
    : view_(view), context_(context), shaper_(Move(shaper)), mode_(mode) {
}

uint32 BrowserAssetSource::RootCount() const noexcept {
    return static_cast<uint32>(view_.Shown().Size());
}

uint64 BrowserAssetSource::RootKey(uint32 index) const noexcept {
    const Span<const uint32> shown = view_.Shown();
    return index < shown.Size() ? shown[index] : BrowserNoItem;
}

Result<SharedPtr<Element>> BrowserAssetSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<BrowserAssetRow>::TryMake(allocator, allocator, view_, mode_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize(context_, shaper_);
    return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

Result<void> BrowserAssetSource::BindRow(Element& row, TableItem item) noexcept {
    return StaticElementCast<BrowserAssetRow>(row).Bind(item);
}

void BrowserAssetSource::SetRowSelected(Element& row, TableItem, bool selected) noexcept {
    StaticElementCast<BrowserAssetRow>(row).SetSelected(selected);
}

} // namespace rocks::ui::gallery
