#include "ProjectCategorySource.h"

#include "ProjectCategoryTile.h"
#include "NewProjectView.h"

namespace rocks::editor {

ProjectCategorySource::ProjectCategorySource(NewProjectView& view) noexcept : view_(view) {
}

uint32 ProjectCategorySource::RootCount() const noexcept {
    return static_cast<uint32>(view_.CategoryCount());
}

uint64 ProjectCategorySource::RootKey(uint32 index) const noexcept {
    return NewProjectView::KeyOf(index);
}

Result<SharedPtr<ui::Element>> ProjectCategorySource::CreateRow(Allocator& allocator) noexcept {
    auto tile = SharedPtr<ProjectCategoryTile>::TryMake(allocator, allocator, view_.Shaper());
    if (!tile) {
        return Result<SharedPtr<ui::Element>>::Failure(tile.Error());
    }

    auto ready = tile.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(tile.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ProjectCategorySource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = NewProjectView::IndexOf(item.key);
    if (index >= view_.CategoryCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<ProjectCategoryTile>(row).Bind(view_.CategoryName(index),
                                                                view_.CategoryPicture(index));
}

void ProjectCategorySource::SetRowSelected(ui::Element& row, ui::TableItem,
                                           bool selected) noexcept {
    ui::StaticElementCast<ProjectCategoryTile>(row).SetSelected(selected);
}

} // namespace rocks::editor
