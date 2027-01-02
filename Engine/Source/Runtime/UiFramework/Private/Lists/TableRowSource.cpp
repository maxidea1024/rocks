#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

Result<void> TableRowSource::AppendSelectionAncestors(Array<uint64>&) const noexcept {
    return Result<void>::Success();
}

uint32 TableRowSource::ChildCount(uint64) const noexcept {
    return 0;
}

uint64 TableRowSource::ChildKey(uint64, uint32) const noexcept {
    return 0;
}

Optional<uint32> TableRowSource::FindRootIndex(uint64 key) const noexcept {
    const uint32 count = RootCount();
    for (uint32 i = 0; i < count; ++i) {
        if (RootKey(i) == key) {
            return i;
        }
    }

    return {};
}

uint32 TableRowSource::RowKind(const TableItem&) const noexcept {
    return 0;
}

Result<SharedPtr<Element>> TableRowSource::CreateRowOfKind(uint32, Allocator& allocator) noexcept {
    return CreateRow(allocator);
}

Result<void> TableRowSource::UpdateRow(Element& row, TableItem, TableItem item) noexcept {
    return BindRow(row, item);
}

void TableRowSource::SetRowSelected(Element&, TableItem, bool) noexcept {
}

void TableRowSource::ReleaseRow(Element&, TableItem) noexcept {
}

void TableRowSource::DiscardRow(Element&) noexcept {
}

bool TableRowSource::IsItemSelectable(TableItem) const noexcept {
    return true;
}

bool TableRowSource::IsRowSelectable(Element&, TableItem) noexcept {
    return true;
}

void TableRowSource::BeginHierarchy() noexcept {
}

void TableRowSource::EndHierarchy(bool) noexcept {
}

} // namespace rocks::ui
