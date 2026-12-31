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

Result<void> AgentChatSignalWriter::PutTool(AgentChatTool&& tool) noexcept {
    auto made = UniquePtr<AgentChatTool>::TryMake(allocator, Move(tool));
    auto added = made ? Add(AgentChatSignalKind::Tool, {})
                      : Result<AgentChatSignal*>::Failure(made.Error());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->tool = Move(made.Value());
    return Result<void>::Success();
}

Result<void> AgentChatSignalWriter::Ask(AgentChatRequest&& request) noexcept {
    auto made = UniquePtr<AgentChatRequest>::TryMake(allocator, Move(request));
    auto added = made ? Add(AgentChatSignalKind::Asked, {})
                      : Result<AgentChatSignal*>::Failure(made.Error());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->request = Move(made.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor
