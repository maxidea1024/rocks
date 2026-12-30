#include "ProjectsRowSource.h"

#include "ProjectsRow.h"
#include "ProjectsView.h"

namespace rocks::editor {

ProjectsRowSource::ProjectsRowSource(ProjectsView& view) noexcept : view_(view) {
}

uint32 ProjectsRowSource::RootCount() const noexcept {
    return static_cast<uint32>(view_.Count());
}

uint64 ProjectsRowSource::RootKey(uint32 index) const noexcept {
    return ProjectsView::KeyOf(index);
}

Result<SharedPtr<ui::Element>> ProjectsRowSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ProjectsRow>::TryMake(allocator, allocator, view_.Shaper());
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ProjectsRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = ProjectsView::IndexOf(item.key);
    if (index >= view_.Count()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<ProjectsRow>(row).Bind(item, view_.RowContent(index));
}

void ProjectsRowSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<ProjectsRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
