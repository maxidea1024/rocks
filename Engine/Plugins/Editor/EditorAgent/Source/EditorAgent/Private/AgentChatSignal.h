#pragma once

#include "AgentChatOption.h"
#include "AgentChatPlanStep.h"
#include "AgentChatRequest.h"
#include "AgentChatTool.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

enum class AgentChatSignalKind : uint8 {
    Ready,           // 말할 수 있다
    Started,         // text는 다음에 이어 갈 대화 ID다
    Busy,            // 에이전트가 일하기 시작했다(말을 보내지 않았어도 온다)
    Fragment,        // text는 답의 다음 조각이다
    Message,         // text는 다 쓴 답 하나다. 앞서 온 조각을 대신한다
    ThoughtFragment, // text는 생각의 다음 조각이다
    Tool,            // tool이 부르거나 바뀐 도구다. ID가 같으면 앞의 것에 덮는다
    Plan,            // steps가 할 일 전부다
    Options,         // options가 고를 것 전부다
    OptionSet,       // text는 바뀐 선택의 ID다
    OptionRefused,   // text는 바꾸지 못한 선택의 ID다. 앞 값으로 돌린다
    Asked,           // request가 있다
    AskWithdrawn,    // text는 거둔 물음의 key다
    Title,           // text는 에이전트가 지은 제목이다
    Usage,           // contextUsed와 contextSize가 있다
    Retry,           // 모델에 다시 묻는 중이다
    Problem,         // 차례는 이어지지만 사용자가 알아야 한다. fault가 있다
    Finished         // 차례가 끝났다. fault가 None이 아니면 실패다
};

// 대화에 보일 문제의 종류다. 글은 창이 언어에 맞게 짓는다.
enum class AgentChatFault : uint8 {
    None,
    Reported,        // text가 에이전트가 말한 까닭이다
    NoEditor,        // 에이전트가 이 에디터와 잇지 못했다
    Forgot,          // 앞 대화를 이어 가지 못해 새로 시작했다
    SignIn,          // 로그인이 필요하다. text는 에이전트의 말이다
    StoppedEarly,    // 끝까지 답하지 않았다. text는 까닭이다
    NotChanged,      // 선택을 바꾸지 못했다. text는 선택의 ID다
    NotStarted,      // 대화를 시작하기 전에 프로그램이 끝났다. text는 오류 출력이다
    Ended,           // 답하던 프로그램이 끝났다. text는 오류 출력이다
    PicturesDropped, // 프로그램이 그림을 받지 않아 붙인 그림을 빼고 보냈다
    NotOffered,      // 저장해 둔 선택을 에이전트가 이제 주지 않는다. text는 그 값이다
    Damaged          // 기록의 일부를 읽지 못했다. text는 잃은 줄의 수다
};

// 에이전트 프로그램이 쓴 줄에서 대화 창이 보일 것만 뽑은 것이다.
struct AgentChatSignal {
    explicit AgentChatSignal(Allocator& allocator) noexcept
        : text(allocator), steps(allocator), options(allocator) {
    }

    AgentChatSignalKind kind = AgentChatSignalKind::Fragment;
    AgentChatFault fault = AgentChatFault::None;
    // Finished에서만 쓴다. 참이면 프로그램을 끝내야 다음 말을 할 수 있다.
    bool restart = false;
    // Finished에서만 쓴다. 사용자가 멈춘 차례다.
    bool cancelled = false;
    String text;
    UniquePtr<AgentChatTool> tool;
    UniquePtr<AgentChatRequest> request;
    Array<AgentChatPlanStep> steps;
    Array<AgentChatOption> options;
    // Finished의 토큰 수다. 읽은 것에는 캐시에서 읽은 것이 들어 있다. 모르면 0이다.
    uint64 tokensRead = 0;
    uint64 tokensCached = 0;
    uint64 tokensWritten = 0;
    // Usage다. 모르면 0이다.
    uint64 contextUsed = 0;
    uint64 contextSize = 0;
};

// 신호를 뒤에 붙인다. 규격들이 함께 쓴다.
struct AgentChatSignalWriter {
    Allocator& allocator;
    Array<AgentChatSignal>& signals;

    // 돌려준 포인터는 다음 Add까지 유효하다. 실패는 할당 오류다.
    Result<AgentChatSignal*> Add(AgentChatSignalKind kind, StringView text) noexcept;
    Result<void> Put(AgentChatSignalKind kind, StringView text,
                     AgentChatFault fault = AgentChatFault::None) noexcept;
    Result<void> PutTool(AgentChatTool&& tool) noexcept;
    Result<void> Ask(AgentChatRequest&& request) noexcept;
};

} // namespace rocks::editor
