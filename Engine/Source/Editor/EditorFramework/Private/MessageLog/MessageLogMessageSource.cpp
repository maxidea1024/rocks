#include "MessageLogMessageSource.h"

#include "MessageLogMessageRow.h"
#include "MessageLogView.h"

namespace rocks::editor {

MessageLogMessageSource::MessageLogMessageSource(MessageLogView& view) noexcept : view_(view) {
}

uint32 MessageLogMessageSource::RootCount() const noexcept {
    return static_cast<uint32>(view_.VisibleCount());
}

uint64 MessageLogMessageSource::RootKey(uint32 index) const noexcept {
    return MessageLogView::KeyOf(index);
}

Result<SharedPtr<ui::Element>> MessageLogMessageSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<MessageLogMessageRow>::TryMake(allocator, allocator, view_.Shaper());
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    MessageLogView* view = &view_;
    auto ready = row.Value()->Initialize(
        MessageLogMessageRow::OpenHandler::CreateLambda([view](uint64 key) noexcept {
            const usize index = MessageLogView::IndexOf(key);
            if (index < view->VisibleCount()) {
                view->OpenMessageSource(view->VisibleMessage(index));
            }
        }));
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> MessageLogMessageSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = MessageLogView::IndexOf(item.key);
    const MessageLogListing* listing = view_.SelectedListingObject();
    if (listing == nullptr || index >= view_.VisibleCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<MessageLogMessageRow>(row).Bind(
        item, listing->At(view_.VisibleMessage(index)));
}

void MessageLogMessageSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                             bool selected) noexcept {
    ui::StaticElementCast<MessageLogMessageRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
