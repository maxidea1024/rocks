#include "OutlinerRowSource.h"

#include "OutlinerRow.h"
#include "OutlinerView.h"

namespace rocks::ui::gallery {

OutlinerRowSource::OutlinerRowSource(OutlinerView& view, GalleryContext& context,
                                     SharedPtr<TextShaper> shaper) noexcept
    : view_(view), context_(context), shaper_(Move(shaper)) {
}

uint32 OutlinerRowSource::RootCount() const noexcept {
    const OutlinerItem* world = view_.Model().Find(view_.Model().WorldId());
    return world && world->included ? 1u : 0u;
}

uint64 OutlinerRowSource::RootKey(uint32) const noexcept {
    return view_.Model().WorldId();
}

uint32 OutlinerRowSource::ChildCount(uint64 parent) const noexcept {
    return view_.Model().ChildCount(static_cast<uint32>(parent));
}

uint64 OutlinerRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return view_.Model().ChildAt(static_cast<uint32>(parent), index);
}

Result<SharedPtr<Element>> OutlinerRowSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<OutlinerRow>::TryMake(allocator, allocator, view_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize(context_, shaper_);
    return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

Result<void> OutlinerRowSource::BindRow(Element& row, TableItem item) noexcept {
    return StaticElementCast<OutlinerRow>(row).Bind(item);
}

void OutlinerRowSource::SetRowSelected(Element& row, TableItem, bool selected) noexcept {
    StaticElementCast<OutlinerRow>(row).SetSelected(selected);
}

} // namespace rocks::ui::gallery
