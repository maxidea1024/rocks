#include "AgentChatAttachment.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<AgentChatAttachment> AgentChatAttachment::TryClone(Allocator& allocator) const noexcept {
    AgentChatAttachment copy(allocator);
    copy.kind = kind;
    copy.object = object;
    Result<void> copied = copy.name.TryAssign(name.View());
    if (copied) {
        copied = copy.detail.TryAssign(detail.View());
    }

    if (copied) {
        copied = copy.content.TryAssign(content.View());
    }

    if (copied) {
        copied = copy.image.TryAppend(image.View());
    }

    return copied ? Result<AgentChatAttachment>::Success(Move(copy))
                  : Result<AgentChatAttachment>::Failure(copied.Error());
}

} // namespace rocks::editor
