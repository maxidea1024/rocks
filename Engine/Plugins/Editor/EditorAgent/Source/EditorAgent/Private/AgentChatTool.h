#pragma once

#include "AgentChatFileChange.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 도구가 하는 일의 종류다. 아이콘과 하는 일의 글을 고른다.
enum class AgentChatToolKind : uint8 {
    Other,
    Level, // 이 에디터가 준 도구다. name은 도구의 이름이다(state, edit, …)
    Read,
    Search,
    Edit,
    Delete,
    Move,
    Command,
    Fetch,
    Think
};

enum class AgentChatToolState : uint8 {
    Waiting, // 허락을 기다린다
    Running,
    Done,
    Failed,
    Declined,  // 사용자가 허락하지 않았다
    Cancelled, // 차례가 멈췄다
    Unknown    // 차례가 끝났는데 결과를 듣지 못했다
};

// 에이전트가 부른 도구 하나다. 규격이 알린 것만 채운다.
struct AgentChatTool {
    // 화면에 보일 사본의 상한이다. 넘으면 자르고 표시한다.
    static constexpr usize MaxInputBytes = usize{16} << 10;
    static constexpr usize MaxOutputBytes = usize{32} << 10;
    static constexpr usize MaxActivityBytes = usize{16} << 10;

    explicit AgentChatTool(Allocator& allocator) noexcept
        : id(allocator), name(allocator), title(allocator), subject(allocator), input(allocator),
          output(allocator), activity(allocator), files(allocator) {
    }

    // 앞서 알린 것 위에 새로 알린 것을 덮는다. 새 것에서 빈 글과 빈 목록은 알리지 않은 것이다.
    void Merge(AgentChatTool&& news) noexcept;
    Result<void> SetInput(StringView text) noexcept;
    Result<void> SetOutput(StringView text) noexcept;

    bool IsOpen() const noexcept {
        return state == AgentChatToolState::Waiting || state == AgentChatToolState::Running;
    }

    String id;
    // 규격이 부르는 이름이다. Level이면 앞머리를 뗀 도구 이름이다.
    String name;
    // 에이전트가 지은 하는 일의 글이다. 비면 종류와 subject로 짓는다.
    String title;
    // 대상이다: 파일 이름, 찾는 글, 명령줄, 편집의 제목.
    String subject;
    String input;
    String output;
    // 이 도구가 띄운 하위 에이전트가 부른 것들이다(한 줄에 하나). Merge가 뒤에 잇는다.
    String activity;
    Array<AgentChatFileChange> files;
    // 시작하고 끝난 때다(AgentChatClock의 ms). 모르면 0이다.
    uint64 started = 0;
    uint64 ended = 0;
    // 다루는 객체의 수다. 모르면 0이다.
    uint32 count = 0;
    AgentChatToolKind kind = AgentChatToolKind::Other;
    AgentChatToolState state = AgentChatToolState::Running;
    // 이 알림이 상태를 말하는지다. 거짓이면 Merge가 앞 상태를 남긴다.
    bool tellsState = true;
    bool inputCut = false;
    bool outputCut = false;
};

} // namespace rocks::editor
