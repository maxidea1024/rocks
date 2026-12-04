#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

uint32 TableRowSource::ChildCount(uint64) const noexcept {
    return 0;
}

uint64 TableRowSource::ChildKey(uint64, uint32) const noexcept {
    return 0;
}

uint32 TableRowSource::RowKind(const TableItem&) const noexcept {
    return 0;
}

Result<SharedPtr<Element>> TableRowSource::CreateRowOfKind(uint32, Allocator& allocator) noexcept {
    return CreateRow(allocator);
}

void TableRowSource::SetRowSelected(Element&, TableItem, bool) noexcept {
}

void TableRowSource::ReleaseRow(Element&, TableItem) noexcept {
}

} // namespace rocks::ui
