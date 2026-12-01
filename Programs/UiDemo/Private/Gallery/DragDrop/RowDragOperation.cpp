#include "RowDragOperation.h"

#include "ReorderList.h"

namespace rocks::ui::gallery {

RowDragOperation::RowDragOperation(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                   WeakPtr<Element> list, usize row) noexcept
    : GalleryDragOperation(allocator, Move(shaper)), list_(Move(list)), row_(row) {
}

ReorderList* RowDragOperation::List() const noexcept {
    const SharedPtr<Element> list = list_.Lock();
    return list ? ElementCast<ReorderList>(list.Get()) : nullptr;
}

usize RowDragOperation::Row() const noexcept {
    return row_;
}

void RowDragOperation::RemoveFromSource() noexcept {
    if (ReorderList* list = List()) {
        list->RemoveRow(row_);
    }
}

} // namespace rocks::ui::gallery
