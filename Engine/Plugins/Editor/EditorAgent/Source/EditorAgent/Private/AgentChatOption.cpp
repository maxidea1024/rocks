#include "AgentChatOption.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<AgentChatOption> AgentChatOption::TryClone(Allocator& allocator) const noexcept {
    AgentChatOption copy(allocator);
    copy.kind = kind;
    auto copied = copy.id.TryAssign(id.View());
    if (copied) {
        copied = copy.name.TryAssign(name.View());
    }

    if (copied) {
        copied = copy.current.TryAssign(current.View());
    }

    for (const AgentChatChoice& choice : choices) {
        AgentChatChoice made(allocator);
        if (copied) {
            copied = made.value.TryAssign(choice.value.View());
        }

        if (copied) {
            copied = made.name.TryAssign(choice.name.View());
        }

        if (copied) {
            copied = made.note.TryAssign(choice.note.View());
        }

        if (copied) {
            copied = copy.choices.TryPushBack(Move(made));
        }
    }

    return copied ? Result<AgentChatOption>::Success(Move(copy))
                  : Result<AgentChatOption>::Failure(copied.Error());
}

} // namespace rocks::editor
