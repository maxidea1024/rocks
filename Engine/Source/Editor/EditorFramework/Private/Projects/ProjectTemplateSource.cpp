#include "ProjectTemplateSource.h"

#include "../Home/HomeTile.h"
#include "NewProjectView.h"

namespace rocks::editor {

ProjectTemplateSource::ProjectTemplateSource(NewProjectView& view) noexcept : view_(view) {
}

uint32 ProjectTemplateSource::RootCount() const noexcept {
    return static_cast<uint32>(view_.TemplateCount());
}

uint64 ProjectTemplateSource::RootKey(uint32 index) const noexcept {
    return NewProjectView::KeyOf(index);
}

Result<SharedPtr<ui::Element>> ProjectTemplateSource::CreateRow(Allocator& allocator) noexcept {
    auto tile = SharedPtr<HomeTile>::TryMake(allocator, allocator, view_.Shaper());
    if (!tile) {
        return Result<SharedPtr<ui::Element>>::Failure(tile.Error());
    }

    auto ready = tile.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(tile.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ProjectTemplateSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = NewProjectView::IndexOf(item.key);
    if (index >= view_.TemplateCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<HomeTile>(row).Bind(item, view_.TemplateContent(index));
}

void ProjectTemplateSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                           bool selected) noexcept {
    ui::StaticElementCast<HomeTile>(row).SetSelected(selected);
}

} // namespace rocks::editor
