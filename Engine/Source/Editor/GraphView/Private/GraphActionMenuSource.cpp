#include "GraphActionMenuSource.h"

#include "GraphActionMenuRow.h"

#include <GraphView/GraphActionMenu.h>

namespace rocks::editor {

GraphActionMenuSource::GraphActionMenuSource(GraphActionMenu& menu) noexcept : menu_(menu) {
}

uint32 GraphActionMenuSource::RootCount() const noexcept {
    return menu_.ChildCount(0);
}

uint64 GraphActionMenuSource::RootKey(uint32 index) const noexcept {
    return menu_.ChildKey(0, index);
}

uint32 GraphActionMenuSource::ChildCount(uint64 parent) const noexcept {
    return menu_.ChildCount(parent);
}

uint64 GraphActionMenuSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return menu_.ChildKey(parent, index);
}

Result<SharedPtr<ui::Element>> GraphActionMenuSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<GraphActionMenuRow>::TryMake(allocator, allocator, menu_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> GraphActionMenuSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<GraphActionMenuRow>(row).Bind(item);
}

} // namespace rocks::editor
