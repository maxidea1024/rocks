#include "SubtreeRecord.h"

#include <EditorBackend/Transactions/ObjectRemapTable.h>

// 구조 기록의 reload remap이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 4).
namespace rocks::editor::detail {

namespace {

// list에 ended handle이 있는지다.
bool AnySubtreeHandleEnded(Span<const ObjectHandle> list, const ObjectRemapTable& table) noexcept {
    for (const ObjectHandle handle : list) {
        if (table.IsEnded(handle)) {
            return true;
        }
    }

    return false;
}

// list의 handle을 제자리에서 바꾼다(ended는 null — 호출자가 미리 거른 목록에만 쓴다).
void MapSubtreeHandles(Array<ObjectHandle>& list, const ObjectRemapTable& table) noexcept {
    for (ObjectHandle& handle : list) {
        handle = table.Map(handle);
    }
}

// 있음 쪽 노드 목록을 바꾸고 ended 노드를 뺀다(순서 유지 — 제자리, 할당 없음).
void MapPresentNodes(Array<ObjectHandle>& nodes, const ObjectRemapTable& table) noexcept {
    usize kept = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        const ObjectHandle mapped = table.Map(nodes[index]);
        if (!mapped.IsNull()) {
            nodes[kept++] = mapped;
        }
    }

    (void)nodes.TryResize(kept); // 축소는 실패하지 않는다
}

} // namespace

Result<void> SubtreeRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    // 먼저 되살리거나 다시 이을 객체가 끝났는지 모두 본다(Destroyed면 아무것도 바꾸지 않는다).
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (table.IsEnded(entry->root) || table.IsEnded(entry->owner) ||
            AnySubtreeHandleEnded(entry->imports.View(), table)) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }
    }

    if (auto attached = attach_.RemapObjects(table); !attached) {
        return attached;
    }

    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        entry->root = table.Map(entry->root);
        entry->owner = table.Map(entry->owner);
        MapSubtreeHandles(entry->imports, table);
        MapSubtreeHandles(entry->strongImports, table);
        MapSubtreeHandles(entry->orderedChildren, table);
        for (ChildOrder& order : entry->orders) {
            order.parent = table.Map(order.parent);
        }

        // 없음 쪽 노드는 hold 슬롯이라 살아 있지 않아 표에 없다(바꿀 것이 없다).
        if (entry->present) {
            MapPresentNodes(entry->nodes, table);
        }

        // 옛 객체 고정을 놓는다 — 기록부가 끝에 RefreshAllPins로 새 handle에 다시 잡는다.
        entry->pins.Clear();
        entry->presentPin.Reset();
    }

    return RebuildObjects();
}

} // namespace rocks::editor::detail
