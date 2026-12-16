#include "MessageLogCategorySource.h"

#include "MessageLogCategoryRow.h"
#include "MessageLogView.h"

namespace rocks::editor {

MessageLogCategorySource::MessageLogCategorySource(MessageLogView& view) noexcept : view_(view) {
}

uint32 MessageLogCategorySource::RootCount() const noexcept {
    return static_cast<uint32>(view_.CategoryCount());
}

uint64 MessageLogCategorySource::RootKey(uint32 index) const noexcept {
    return MessageLogView::KeyOf(index);
}

Result<SharedPtr<ui::Element>> MessageLogCategorySource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<MessageLogCategoryRow>::TryMake(allocator, allocator, view_.Shaper());
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> MessageLogCategorySource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = MessageLogView::IndexOf(item.key);
    if (index >= view_.CategoryCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<MessageLogCategoryRow>(row).Bind(item, view_.CategoryName(index));
}

void MessageLogCategorySource::SetRowSelected(ui::Element& row, ui::TableItem,
                                              bool selected) noexcept {
    ui::StaticElementCast<MessageLogCategoryRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
