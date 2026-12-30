#include "ColumnSource.h"

#include "ColumnRow.h"

namespace rocks::ui::gallery {

ColumnSource::ColumnSource(const ColumnTable& table, GalleryContext& context,
                           const HeaderRow& header) noexcept
    : table_(table), context_(context), header_(header) {
}

uint32 ColumnSource::RootCount() const noexcept {
    return table_.Count();
}

uint64 ColumnSource::RootKey(uint32 index) const noexcept {
    return ColumnTable::KeyOf(table_.RowAt(index));
}

Result<SharedPtr<Element>> ColumnSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ColumnRow>::TryMake(allocator, allocator, context_, header_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

Result<void> ColumnSource::BindRow(Element& row, TableItem item) noexcept {
    return StaticElementCast<ColumnRow>(row).Bind(ColumnTable::RowOf(item.key));
}

} // namespace rocks::ui::gallery
