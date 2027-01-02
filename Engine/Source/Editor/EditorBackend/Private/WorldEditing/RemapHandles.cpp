#include "RemapHandles.h"

#include <EditorBackend/Transactions/ObjectRemapTable.h>

namespace rocks::editor::detail {

bool AnyHandleEnded(Span<const ObjectHandle> list, const ObjectRemapTable& table) noexcept {
    for (const ObjectHandle handle : list) {
        if (table.IsEnded(handle)) {
            return true;
        }
    }

    return false;
}

bool MapHandle(ObjectHandle& handle, const ObjectRemapTable& table) noexcept {
    const ObjectHandle mapped = table.Map(handle);
    const bool changed = mapped != handle;
    handle = mapped;
    return changed;
}

bool MapHandles(Array<ObjectHandle>& list, const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (ObjectHandle& handle : list) {
        changed = MapHandle(handle, table) || changed;
    }

    return changed;
}

bool MapLiveHandles(Array<ObjectHandle>& list, const ObjectRemapTable& table) noexcept {
    bool changed = false;
    usize kept = 0;
    for (usize index = 0; index < list.Size(); ++index) {
        const ObjectHandle mapped = table.Map(list[index]);
        changed = changed || mapped != list[index];
        if (!mapped.IsNull()) {
            list[kept++] = mapped;
        }
    }

    (void)list.TryResize(kept); // 축소는 실패하지 않는다
    return changed;
}

} // namespace rocks::editor::detail
