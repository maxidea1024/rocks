#include "AgentChatMode.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<void> AddAgentChatModes(StringView current, bool takesAuto,
                               Array<AgentChatOption>& options) noexcept {
    constexpr StringView Modes[] = {AgentChatMode::Manual, AgentChatMode::Level,
                                    AgentChatMode::Files,  AgentChatMode::Plan,
                                    AgentChatMode::Auto,   AgentChatMode::Bypass};
    Allocator& allocator = options.GetAllocator();
    AgentChatOption option(allocator);
    option.kind = AgentChatOptionKind::Mode;
    Result<void> made = option.id.TryAssign(AgentChatMode::Option);
    if (made) {
        made = option.current.TryAssign(current);
    }

    for (const StringView mode : Modes) {
        if (!made || (mode == AgentChatMode::Auto && !takesAuto)) {
            continue;
        }

        AgentChatChoice choice(allocator);
        made = choice.value.TryAssign(mode);
        if (made) {
            made = option.choices.TryPushBack(Move(choice));
        }
    }

    return made ? options.TryPushBack(Move(option)) : Move(made);
}

} // namespace rocks::editor
