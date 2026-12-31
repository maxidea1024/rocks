#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 에이전트가 파일 하나에 한 일이다. 허락을 물을 때는 하려는 일이고, 도구가 끝난 뒤에는 한 일이다.
struct AgentChatFileChange {
    explicit AgentChatFileChange(Allocator& allocator) noexcept
        : path(allocator), before(allocator), after(allocator) {
    }

    Result<AgentChatFileChange> TryClone(Allocator& allocator) const noexcept;

    String path;
    // 파일 전체가 아니라 바뀐 자리만 들어 있을 수 있다(whole이 거짓).
    String before;
    String after;
    // before와 after가 파일 전체다. 참일 때만 되돌릴 수 있다.
    bool whole = false;
    // 없던 파일을 만들었다.
    bool created = false;
};

} // namespace rocks::editor
