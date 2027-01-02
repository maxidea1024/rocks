#pragma once

#include "IndexTableRun.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

struct AssetIndexEntry;

namespace asset_index_detail {

// 정렬된 항목 테이블 하나에서 몇 개를 빼고 더하는 계획이다. 빼고 더할 자리를 이진 검색으로 찾고,
// 그 사이의 구간만 제자리에서 옮긴다. 테이블을 다시 정렬하거나 통째로 복사하지 않는다.
//
//   IndexTableEdit edit(allocator);
//   if (auto planned = edit.Plan(table, removed, added, &CompareIndexPath); !planned) { ... }
//   edit.Apply(table);   // 할당하지 않는다
class IndexTableEdit {
public:
    using Compare = int (*)(const AssetIndexEntry&, const AssetIndexEntry&) noexcept;

    explicit IndexTableEdit(Allocator& allocator) noexcept;

    // removed는 테이블에 있는 서로 다른 항목이고 added는 새 항목이다. 둘 다 차례는 상관없다.
    // 결과가 들어갈 자리를 table에 미리 잡는다. 담긴 것은 바꾸지 않는다. 오류: 할당 실패.
    Result<void> Plan(Array<AssetIndexEntry*>& table, Span<AssetIndexEntry* const> removed,
                      Span<AssetIndexEntry* const> added, Compare compare) noexcept;

    // 계획한 뒤로 바뀌지 않은 테이블을 고친다.
    void Apply(Array<AssetIndexEntry*>& table) noexcept;

    // 뺄 항목의 자리다(오름차순).
    Span<const usize> RemovedAt() const noexcept {
        return removedAt_.View();
    }

    // 더할 항목이다(테이블의 순서).
    Span<AssetIndexEntry* const> Added() const noexcept {
        return added_.View();
    }

private:
    Result<void> PlanRuns(usize tableSize, Span<const usize> insertAt) noexcept;

    Array<usize> removedAt_;
    Array<AssetIndexEntry*> added_;
    // added_가 들어갈 자리다(고친 뒤의 첨자).
    Array<usize> addedAt_;
    // 자리가 바뀌는 구간만 있다.
    Array<IndexTableRun> runs_;
    usize size_ = 0;
};

} // namespace asset_index_detail

} // namespace rocks
