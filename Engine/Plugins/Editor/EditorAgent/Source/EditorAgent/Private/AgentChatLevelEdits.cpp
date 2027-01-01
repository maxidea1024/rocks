#include "AgentChatLevelEdits.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<void> AddAgentChatLevelEdits(StringView current, Array<AgentChatOption>& options) noexcept {
    for (usize index = options.Size(); index-- > 0;) {
        if (options[index].id.View() == AgentChatLevelEdits::Option) {
            static_cast<void>(options.TryRemoveAt(index));
        }
    }

    constexpr StringView Values[] = {AgentChatLevelEdits::Ask, AgentChatLevelEdits::Allow};
    Allocator& allocator = options.GetAllocator();
    AgentChatOption option(allocator);
    Result<void> made = option.id.TryAssign(AgentChatLevelEdits::Option);
    if (made) {
        made = option.current.TryAssign(current);
    }

    for (const StringView value : Values) {
        AgentChatChoice choice(allocator);
        if (made) {
            made = choice.value.TryAssign(value);
        }

        if (made) {
            made = option.choices.TryPushBack(Move(choice));
        }
    }

    return made ? options.TryPushBack(Move(option)) : Move(made);
}

} // namespace rocks::editor
