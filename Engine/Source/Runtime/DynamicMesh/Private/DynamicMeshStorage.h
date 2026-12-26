#pragma once

#include <Core/Assert.h>
#include <Core/Containers/SparseArray.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks::detail {

// 자리를 잡아 둔 저장소에 더한다.
template <typename Item>
uint32 AddReserved(SparseArray<Item>& items, const Item& item) noexcept {
    auto added = items.TryAdd(item);
    ROCKS_ASSERT(added.IsOk());
    return static_cast<uint32>(added.Value());
}

// 있는 요소를 지운다.
template <typename Item>
void RemoveExisting(SparseArray<Item>& items, uint32 id) noexcept {
    const bool removed = items.TryRemoveAt(id).IsOk();
    ROCKS_ASSERT(removed);
}

} // namespace rocks::detail
