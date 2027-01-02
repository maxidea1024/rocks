#include "IndexTableEdit.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Platform/Memory.h>

namespace rocks::asset_index_detail {

namespace IndexTableEdit_cpp {

namespace {

void MoveRun(Array<AssetIndexEntry*>& table, const IndexTableRun& run) noexcept {
    platform::MemoryMove(table.Data() + run.target, table.Data() + run.first,
                         run.count * sizeof(AssetIndexEntry*));
}

} // namespace

} // namespace IndexTableEdit_cpp

IndexTableEdit::IndexTableEdit(Allocator& allocator) noexcept
    : removedAt_(allocator), added_(allocator), addedAt_(allocator), runs_(allocator) {
}

Result<void> IndexTableEdit::Plan(Array<AssetIndexEntry*>& table,
                                  Span<AssetIndexEntry* const> removed,
                                  Span<AssetIndexEntry* const> added, Compare compare) noexcept {
    const auto before = [compare](const AssetIndexEntry* left,
                                  const AssetIndexEntry* right) noexcept {
        return compare(*left, *right) < 0;
    };
    removedAt_.Clear();
    added_.Clear();
    addedAt_.Clear();
    runs_.Clear();
    if (auto reserved = removedAt_.TryReserve(removed.Size()); !reserved) {
        return reserved;
    }

    for (const AssetIndexEntry* entry : removed) {
        (void)removedAt_.TryPushBack(algo::LowerBound(table.View(), entry, before));
    }

    algo::Sort(removedAt_.View());
    // 순서가 같은 항목이 여럿이면 검색이 모두 첫 자리를 준다. 그런 항목은 함께 빠진다.
    for (usize at = 1; at < removedAt_.Size(); ++at) {
        if (removedAt_[at] <= removedAt_[at - 1]) {
            removedAt_[at] = removedAt_[at - 1] + 1;
        }
    }

    if (auto copied = added_.TryAppend(added); !copied) {
        return copied;
    }

    algo::Sort(added_.View(), before);
    Array<usize> insertAt(added_.GetAllocator());
    if (auto reserved = insertAt.TryReserve(added_.Size()); !reserved) {
        return reserved;
    }

    for (const AssetIndexEntry* entry : added_) {
        (void)insertAt.TryPushBack(algo::LowerBound(table.View(), entry, before));
    }

    if (auto planned = PlanRuns(table.Size(), insertAt.View()); !planned) {
        return planned;
    }

    return table.TryEnsureCapacity(size_);
}

Result<void> IndexTableEdit::PlanRuns(usize tableSize, Span<const usize> insertAt) noexcept {
    if (auto reserved = addedAt_.TryReserve(insertAt.Size()); !reserved) {
        return reserved;
    }

    usize first = 0;
    usize target = 0;
    usize removed = 0;
    usize added = 0;
    for (;;) {
        // 다음에 빼거나 더할 자리까지가 한 구간이다.
        usize end = tableSize;
        if (removed < removedAt_.Size()) {
            end = removedAt_[removed];
        }

        if (added < insertAt.Size() && insertAt[added] < end) {
            end = insertAt[added];
        }

        if (first != end && first != target) {
            if (auto pushed = runs_.TryPushBack(IndexTableRun{first, end - first, target});
                !pushed) {
                return pushed;
            }
        }

        target += end - first;
        first = end;
        if (added < insertAt.Size() && insertAt[added] == end) {
            (void)addedAt_.TryPushBack(target);
            ++target;
            ++added;
        } else if (removed < removedAt_.Size()) {
            ++first;
            ++removed;
        } else {
            break;
        }
    }

    size_ = target;
    return Result<void>::Success();
}

void IndexTableEdit::Apply(Array<AssetIndexEntry*>& table) noexcept {
    using namespace IndexTableEdit_cpp;
    ROCKS_ASSERT(table.Capacity() >= size_);
    if (size_ > table.Size()) {
        (void)table.TryResize(size_);
    }

    // 앞으로 가는 구간은 앞에서부터, 뒤로 가는 구간은 뒤에서부터 옮기면 아직 옮기지 않은 구간을
    // 덮어쓰지 않는다. 구간끼리의 차례는 옮긴 뒤에도 같기 때문이다.
    for (const IndexTableRun& run : runs_) {
        if (run.target < run.first) {
            MoveRun(table, run);
        }
    }

    for (usize at = runs_.Size(); at-- > 0;) {
        if (runs_[at].target > runs_[at].first) {
            MoveRun(table, runs_[at]);
        }
    }

    for (usize at = 0; at < added_.Size(); ++at) {
        table[addedAt_[at]] = added_[at];
    }

    (void)table.TryResize(size_);
}

} // namespace rocks::asset_index_detail
