#pragma once

#include "IndexTableEdit.h"

namespace rocks::asset_index_detail {

struct IndexReference;

// AssetIndexTables를 고치는 계획이다. 확정하지 않고 없애면 더하려던 항목도 없앤다.
class IndexTablesEdit {
public:
    explicit IndexTablesEdit(Allocator& allocator) noexcept;
    ~IndexTablesEdit();
    IndexTablesEdit(const IndexTablesEdit&) = delete;
    IndexTablesEdit& operator=(const IndexTablesEdit&) = delete;

    Allocator* allocator = nullptr;
    // 더할 항목이다. 확정하기 전에는 이 계획이 소유한다.
    Array<AssetIndexEntry*> added;
    Array<AssetIndexEntry*> removed;
    IndexTableEdit byPath;
    IndexTableEdit byId;
    IndexTableEdit byOwner;
    // 비어 있지 않으면 확정이 해시 테이블을 이것으로 바꾼다.
    Array<IndexReference*> buckets;
    usize referenceCount = 0;
};

} // namespace rocks::asset_index_detail
