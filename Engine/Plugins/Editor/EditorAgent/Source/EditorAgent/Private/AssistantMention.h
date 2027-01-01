#pragma once

#include "AgentChatAttachment.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// @로 찾은 것 하나다.
struct AssistantMention {
    explicit AssistantMention(Allocator& allocator) noexcept
        : name(allocator), note(allocator), path(allocator) {
    }

    // Actor나 Asset이다.
    AgentChatAttachmentKind kind = AgentChatAttachmentKind::Actor;
    // 글에 들어갈 이름이다.
    String name;
    // 타입이다. 목록에서 이름 옆에 흐리게 보인다.
    String note;
    // Asset의 경로다.
    String path;
    // Actor다.
    ObjectHandle actor{};
};

} // namespace rocks::editor
