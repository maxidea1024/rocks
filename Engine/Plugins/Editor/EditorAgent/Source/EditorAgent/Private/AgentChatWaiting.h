#pragma once

#include "AgentChatAttachment.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 앞 차례가 끝나기를 기다리는 말이다. 붙인 것은 적을 때의 것으로 고정한다.
struct AgentChatWaiting {
    explicit AgentChatWaiting(Allocator& allocator) noexcept
        : text(allocator), attachments(allocator) {
    }

    uint64 number = 0; // 대화 안에서 커지기만 하는 번호다
    String text;
    Array<AgentChatAttachment> attachments;
};

} // namespace rocks::editor
