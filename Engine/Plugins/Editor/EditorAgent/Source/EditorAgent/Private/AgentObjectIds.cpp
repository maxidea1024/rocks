#include "AgentObjectIds.h"

namespace rocks::editor {

uint32 AgentObjectIds::IdOf(ObjectHandle handle, const Guid& entity) noexcept {
    if (handle.IsNull()) {
        return 0;
    }

    if (const uint32* known = byHandle_.Find(handle)) {
        return *known;
    }

    const bool named = entity != Guid{};
    if (named) {
        if (const uint32* known = byEntity_.Find(entity)) {
            const uint32 id = *known;
            if (!byHandle_.Insert(handle, id)) {
                return 0;
            }

            entries_[id - base_ - 1] = handle;
            return id;
        }
    }

    const uint32 id = base_ + static_cast<uint32>(entries_.Size()) + 1;
    if (!entries_.TryPushBack(handle)) {
        return 0;
    }

    // 표에 넣지 못한 번호는 버리지 않고 둔다. 다음에 새 번호를 받을 뿐이다.
    if (!byHandle_.Insert(handle, id) || (named && !byEntity_.Insert(entity, id))) {
        return 0;
    }

    return id;
}

ObjectHandle AgentObjectIds::HandleOf(uint32 id) const noexcept {
    return id > base_ && id - base_ <= entries_.Size() ? entries_[id - base_ - 1] : ObjectHandle{};
}

void AgentObjectIds::Clear() noexcept {
    base_ += static_cast<uint32>(entries_.Size());
    entries_.Clear();
    byHandle_.Clear();
    byEntity_.Clear();
}

} // namespace rocks::editor
