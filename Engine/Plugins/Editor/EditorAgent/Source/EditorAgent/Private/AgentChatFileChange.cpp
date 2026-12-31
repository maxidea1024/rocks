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

} // namespace rocks::editor
