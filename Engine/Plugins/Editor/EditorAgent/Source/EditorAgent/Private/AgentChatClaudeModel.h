#pragma once

#include "AgentChatOption.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// Claude Code가 initialize의 답으로 알린 모델 하나다.
struct AgentChatClaudeModel {
    explicit AgentChatClaudeModel(Allocator& allocator) noexcept
        : choice(allocator), resolved(allocator), efforts(allocator) {
    }

    AgentChatChoice choice;
    // 별칭이 가리키는 실제 모델이다.
    String resolved;
    // 고를 수 있는 노력이다. 비면 고를 수 없는 모델이다.
    Array<String> efforts;
    bool takesAuto = false;
};

} // namespace rocks::editor
