#pragma once

#include "AgentChatDialect.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>

namespace rocks::editor {

// Claude Code의 stream-json이다. 도구 허용은 명령줄에서 정하므로 허락을 묻지 않는다.
class AgentChatClaudeDialect final : public AgentChatDialect {
public:
    explicit AgentChatClaudeDialect(Allocator& allocator) noexcept
        : allocator_(allocator), json_(allocator) {
    }

    Result<void> Open(const AgentChatCommand& command, StringBuilderBase& out) noexcept override;
    Result<void> Say(StringView text, StringBuilderBase& out) noexcept override;
    Result<void> Read(StringView line, Array<AgentChatSignal>& signals,
                      StringBuilderBase& out) noexcept override;
    Result<void> Answer(usize option, StringBuilderBase& out) noexcept override;
    bool Cancel(StringBuilderBase& out) noexcept override;

private:
    Allocator& allocator_;
    JsonDocument json_; // 되쓰는 작업 공간이다
    bool started_ = false;
};

} // namespace rocks::editor
