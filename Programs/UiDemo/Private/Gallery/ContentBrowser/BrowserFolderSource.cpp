#include "BrowserFolderSource.h"

#include "BrowserFolderRow.h"
#include "BrowserView.h"

namespace rocks::ui::gallery {

BrowserFolderSource::BrowserFolderSource(BrowserView& view, GalleryContext& context) noexcept
    : view_(view), context_(context) {
}

uint32 BrowserFolderSource::RootCount() const noexcept {
    return view_.Model().RootId() == BrowserNoItem ? 0u : 1u;
}

uint64 BrowserFolderSource::RootKey(uint32) const noexcept {
    return view_.Model().RootId();
}

uint32 BrowserFolderSource::ChildCount(uint64 parent) const noexcept {
    return view_.Model().FolderCount(static_cast<uint32>(parent));
}

uint64 BrowserFolderSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return view_.Model().FolderAt(static_cast<uint32>(parent), index);
}

Result<SharedPtr<Element>> BrowserFolderSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<BrowserFolderRow>::TryMake(allocator, allocator, view_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize(context_);
    return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

Result<void> BrowserFolderSource::BindRow(Element& row, TableItem item) noexcept {
    return StaticElementCast<BrowserFolderRow>(row).Bind(item);
}

void BrowserFolderSource::SetRowSelected(Element& row, TableItem, bool selected) noexcept {
    StaticElementCast<BrowserFolderRow>(row).SetSelected(selected);
}

} // namespace rocks::ui::gallery
