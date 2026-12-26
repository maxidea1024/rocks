#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SparseArray.h>
#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks::detail {

// 자리를 잡다 난 오류를 편집 결과로 바꾼다.
inline MeshEditStatus ReserveStatus(const Result<void>& reserved) noexcept {
    if (reserved) {
        return MeshEditStatus::Ok;
    }

    return reserved.Error() == ErrorCode::Overflow ||
                   reserved.Error() == ErrorCode::CapacityExceeded
               ? MeshEditStatus::TooManyElements
               : MeshEditStatus::OutOfMemory;
}

inline Result<void> ToResult(MeshEditStatus status) noexcept {
    return status == MeshEditStatus::Ok ? Result<void>::Success()
                                        : Result<void>::Failure(ToErrorCode(status));
}

// 번호가 limit 미만인 자리를 모두 잡는다. 되풀이해 조금씩 늘려도 할당 횟수가 로그로 는다.
template <typename Item>
MeshEditStatus ReserveIds(SparseArray<Item>& items, usize limit) noexcept {
    constexpr usize MaxIds = SparseArray<Item>::MaxSlots;
    if (limit <= items.Capacity()) {
        return MeshEditStatus::Ok;
    }

    if (limit > MaxIds) {
        return MeshEditStatus::TooManyElements;
    }

    const usize grown = ArrayGrowthCapacity(items.Capacity(), limit, sizeof(Item));
    return ReserveStatus(items.TryReserve(grown < MaxIds ? grown : MaxIds));
}

// count개를 더할 자리를 잡는다. 빈 번호를 먼저 쓴다.
template <typename Item>
MeshEditStatus ReserveItems(SparseArray<Item>& items, usize count) noexcept {
    const usize reusable = items.MaxIndex() - items.Size();
    return count <= reusable ? MeshEditStatus::Ok
                             : ReserveIds(items, items.MaxIndex() + (count - reusable));
}

// 자리를 잡아 둔 저장소에 더한다.
template <typename Item>
uint32 AddReserved(SparseArray<Item>& items, const Item& item) noexcept {
    ROCKS_ASSERT(items.Size() < items.Capacity());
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
