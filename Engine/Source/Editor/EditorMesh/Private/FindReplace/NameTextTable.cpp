#include "NameTextTable.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<NameTextId> NameTextTable::Add(StringView text) noexcept {
    using IdResult = Result<NameTextId>;
    if (const NameTextId* const known = ids_.Find(text)) {
        return IdResult::Success(*known);
    }

    String key(allocator_);
    String kept(allocator_);
    if (!key.TryAssign(text) || !kept.TryAssign(text)) {
        return IdResult::Failure(ErrorCode::OutOfMemory);
    }

    const auto id = static_cast<NameTextId>(texts_.Size());
    if (auto added = texts_.TryPushBack(Move(kept)); !added) {
        return IdResult::Failure(added.Error());
    }

    if (auto added = ids_.InsertOrAssign(Move(key), id); !added) {
        (void)texts_.TryRemoveAt(id);
        return IdResult::Failure(ErrorCode::OutOfMemory);
    }

    return IdResult::Success(id);
}

} // namespace rocks::editor
