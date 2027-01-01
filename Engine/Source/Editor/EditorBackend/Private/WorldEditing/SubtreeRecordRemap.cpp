#include "RemapHandles.h"
#include "SubtreeRecord.h"

#include <EditorBackend/Transactions/ObjectRemapTable.h>

// 구조 기록의 reload remap이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 4).
namespace rocks::editor::detail {

Result<bool> SubtreeRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    // 먼저 되살리거나 다시 이을 객체가 끝났는지 모두 본다(Destroyed면 아무것도 바꾸지 않는다).
    // 없음 쪽 항목은 owner가 바뀌어도 되살릴 수 없다 — 붙잡은 슬롯은 (Outer, 이름)으로 맞춰
    // 되살리므로 새 Outer 아래에서는 같은 handle이 되지 않는다(15.13절 4).
    // 끊어 둔 참조의 owner는 없음 쪽 노드라 표에 없다. 값 안의 ended handle은 null이 된다.
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (table.IsEnded(entry->root) || table.IsEnded(entry->owner) ||
            (!entry->present && !table.Fresh(entry->owner).IsNull()) ||
            AnyHandleEnded(entry->imports.View(), table)) {
            return Result<bool>::Failure(ErrorCode::Destroyed);
        }
    }

    auto attached = attach_.RemapObjects(table);
    if (!attached) {
        return attached;
    }

    bool changed = links_.RemapObjects(table) || attached.Value();
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        bool entryChanged = MapHandle(entry->root, table);
        entryChanged = MapHandle(entry->owner, table) || entryChanged;
        entryChanged = MapHandles(entry->imports, table) || entryChanged;
        entryChanged = entry->pins.RemapObjects(table) || entryChanged;
        entryChanged = entry->orders.RemapObjects(table) || entryChanged;

        // 없음 쪽 노드는 hold 슬롯이라 살아 있지 않아 표에 없다(바꿀 것이 없다).
        if (entry->present) {
            entryChanged = MapLiveHandles(entry->nodes, table) || entryChanged;
        }

        // 바뀐 항목만 옛 객체 고정을 놓는다 — 기록부가 끝에 RefreshAllPins로 새 handle에 다시
        // 잡는다(바뀌지 않은 항목의 고정은 그대로 둔다).
        if (entryChanged) {
            entry->pins.ReleaseAll();
            entry->presentPin.Reset();
        }

        changed = changed || entryChanged;
    }

    if (!changed) {
        return Result<bool>::Success(false);
    }

    if (auto rebuilt = RebuildObjects(); !rebuilt) {
        return Result<bool>::Failure(rebuilt.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::editor::detail
