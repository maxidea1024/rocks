#include "ReferenceViewerTreeSource.h"

#include "ReferenceViewerPanel.h"
#include "ReferenceViewerTreeRow.h"

namespace rocks::editor {

ReferenceViewerTreeSource::ReferenceViewerTreeSource(ReferenceViewerPanel& panel,
                                                     ReferenceViewerSide side) noexcept
    : panel_(panel), side_(side) {
}

uint32 ReferenceViewerTreeSource::RootCount() const noexcept {
    return panel_.Model().RootCount(side_);
}

uint64 ReferenceViewerTreeSource::RootKey(uint32 index) const noexcept {
    return panel_.Model().RootKey(side_, index);
}

uint32 ReferenceViewerTreeSource::ChildCount(uint64 parent) const noexcept {
    return panel_.Model().ChildCount(parent);
}

uint64 ReferenceViewerTreeSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return panel_.Model().ChildKey(parent, index);
}

Result<SharedPtr<ui::Element>> ReferenceViewerTreeSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ReferenceViewerTreeRow>::TryMake(allocator, allocator, panel_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ReferenceViewerTreeSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<ReferenceViewerTreeRow>(row).Bind(item);
}

} // namespace rocks::editor
