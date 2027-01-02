#include "IndexTablesEdit.h"

#include "IndexSlot.h"

namespace rocks::asset_index_detail {

IndexTablesEdit::IndexTablesEdit(Allocator& memory) noexcept
    : allocator(&memory), added(memory), removed(memory), byPath(memory), byId(memory),
      byOwner(memory), buckets(memory) {
}

IndexTablesEdit::~IndexTablesEdit() {
    for (AssetIndexEntry* entry : added) {
        IndexSlot::Destroy(*allocator, entry);
    }
}

} // namespace rocks::asset_index_detail
