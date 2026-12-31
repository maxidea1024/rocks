#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 에이전트가 파일 하나에 한 일이다. 허락을 물을 때는 하려는 일이고, 도구가 끝난 뒤에는 한 일이다.
struct AgentChatFileChange {
    // 되돌리려고 갖고 있는 앞뒤 내용의 상한이다. 파일 하나의 한쪽과 대화 하나의 합이다.
    static constexpr usize MaxKeptBytes = usize{1} << 20;
    static constexpr usize MaxChatBytes = usize{50} << 20;

    explicit AgentChatFileChange(Allocator& allocator) noexcept
        : path(allocator), before(allocator), after(allocator) {
    }

    Result<AgentChatFileChange> TryClone(Allocator& allocator) const noexcept;
    // 이어서 한 일을 이 앞의 것에 합친다. 같은 파일이 아니거나 내용이 이어지지 않으면 거짓이다.
    bool TryMerge(AgentChatFileChange& next) noexcept;
    // 내용을 버린다. 이름만 남고 되돌릴 수 없다.
    void DropContent() noexcept;

    usize ContentBytes() const noexcept {
        return before.ByteCount() + after.ByteCount();
    }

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
