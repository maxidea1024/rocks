#include "AgentChatFileChange.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<AgentChatFileChange> AgentChatFileChange::TryClone(Allocator& allocator) const noexcept {
    AgentChatFileChange copy(allocator);
    copy.whole = whole;
    copy.created = created;
    Result<void> copied = copy.path.TryAssign(path.View());
    if (copied) {
        copied = copy.before.TryAssign(before.View());
    }

    if (copied) {
        copied = copy.after.TryAssign(after.View());
    }

    return copied ? Result<AgentChatFileChange>::Success(Move(copy))
                  : Result<AgentChatFileChange>::Failure(copied.Error());
}

bool AgentChatFileChange::TryMerge(AgentChatFileChange& next) noexcept {
    if (!whole || !next.whole || next.created ||
        !EqualsIgnoringAsciiCase(path.View(), next.path.View()) ||
        after.View() != next.before.View()) {
        return false;
    }

    after = Move(next.after);
    return true;
}

void AgentChatFileChange::DropContent() noexcept {
    before = String(before.GetAllocator());
    after = String(after.GetAllocator());
    whole = false;
}

} // namespace rocks::editor
