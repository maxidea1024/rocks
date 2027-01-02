#include "RemapHandles.h"
#include "SubtreeRecord.h"

#include <EditorBackend/Transactions/ObjectRemapTable.h>

// 구조 기록의 reload remap이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 4).
namespace rocks::editor::detail {

bool SubtreeRecord::IsDropped(const SubtreeEntry& entry, const ObjectRemapTable& table) noexcept {
    return table.IsEnded(entry.root) || table.IsEnded(entry.owner) ||
           (!entry.present && !table.Fresh(entry.owner).IsNull());
}

Result<void> SubtreeRecord::CollectDropped(const ObjectRemapTable& table,
                                           Array<ObjectHandle>& out) const noexcept {
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (!IsDropped(*entry, table)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(entry->root); !pushed) {
            return pushed;
        }

        if (auto appended = out.TryAppend(entry->nodes.View()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<bool> SubtreeRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    // Level이 끝나거나 바뀌면 그 안의 기록을 이을 수 없다(Destroyed면 아무것도 바꾸지 않는다).
    if (HasActorRoots()) {
        for (const UniquePtr<SubtreeEntry>& entry : entries_) {
            if (table.IsEnded(entry->owner) ||
                (!entry->present && !table.Fresh(entry->owner).IsNull())) {
                return Result<bool>::Failure(ErrorCode::Destroyed);
            }
        }
    }

    auto attached = attach_.RemapObjects(table);
    if (!attached) {
        return attached;
    }

    bool changed = links_.RemapObjects(table) || attached.Value();
    for (usize index = entries_.Size(); index > 0; --index) {
        if (IsDropped(*entries_[index - 1], table)) {
            (void)entries_.TryRemoveAt(index - 1, 1);
            changed = true;
        }
    }

    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        bool entryChanged = MapHandle(entry->root, table);
        entryChanged = MapHandle(entry->owner, table) || entryChanged;
        entryChanged = entry->imports.Remap(table) || entryChanged;
        entryChanged = entry->pins.Remap(table) || entryChanged;
        entryChanged = entry->orders.RemapObjects(table) || entryChanged;

        // 없음 쪽 노드는 hold 슬롯이라 살아 있지 않아 표에 없다(바꿀 것이 없다).
        if (entry->present) {
            entryChanged = MapLiveHandles(entry->nodes, table) || entryChanged;
        }

        // 바뀐 항목만 옛 객체 고정을 놓는다(import 고정은 Remap이 놓았다) — 기록부가 끝에
        // RefreshAllPins로 새 handle에 다시 잡는다(바뀌지 않은 항목의 고정은 그대로 둔다).
        if (entryChanged) {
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
