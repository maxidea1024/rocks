#include "AgentChatSignal.h"

#include <Core/Move.h>

namespace rocks::editor {

Result<AgentChatSignal*> AgentChatSignalWriter::Add(AgentChatSignalKind kind,
                                                    StringView text) noexcept {
    AgentChatSignal signal(allocator);
    signal.kind = kind;
    if (auto copied = signal.text.TryAssign(text); !copied) {
        return Result<AgentChatSignal*>::Failure(copied.Error());
    }

    return signals.TryEmplaceBack(Move(signal));
}

Result<void> AgentChatSignalWriter::Put(AgentChatSignalKind kind, StringView text,
                                        AgentChatFault fault) noexcept {
    auto added = Add(kind, text);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->fault = fault;
    return Result<void>::Success();
}

StringView AgentChatTextOf(JsonValue value) noexcept {
    return value.IsString() ? value.GetString() : StringView();
}

} // namespace rocks::editor
