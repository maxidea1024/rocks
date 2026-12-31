#pragma once

#include "AgentChatAcpDialect.h"
#include "AgentChatClaudeDialect.h"
#include "AgentChatLink.h"
#include "AgentChatSignal.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 대화를 시작할 수 없는 까닭이다.
enum class AgentChatProblem : uint8 {
    None,
    TurnedOff,     // 프로젝트가 플러그인을 껐다
    NotListening,  // 에디터가 에이전트의 연결을 받지 못한다
    BridgeMissing, // RocksAgent가 없다
    Failed         // 명령을 만들지 못했다
};

enum class AgentChatEntryKind : uint8 {
    User,
    Agent,
    Tool,
    Error
};

// 대화에 보이는 한 덩어리다.
struct AgentChatEntry {
    explicit AgentChatEntry(Allocator& allocator) noexcept : text(allocator) {
    }

    AgentChatEntryKind kind = AgentChatEntryKind::User;
    // Error에서만 쓴다.
    AgentChatFault fault = AgentChatFault::None;
    // 대화 안에서 커지기만 하는 번호다. 새 대화에서도 다시 쓰지 않는다.
    uint64 number = 0;
    // 글이 바뀔 때마다 커진다.
    uint32 revision = 0;
    String text;
};

// 에이전트가 기다리는 허락 하나다.
struct AgentChatRequest {
    explicit AgentChatRequest(Allocator& allocator) noexcept
        : title(allocator), options(allocator) {
    }

    uint64 number = 0; // 커지기만 하는 번호다
    String title;
    Array<String> options;
};

struct AgentChatTokens {
    uint64 read = 0;
    uint64 cached = 0;
    uint64 written = 0;
};

// 에디터 안에서 에이전트와 나누는 대화 하나다. 패널과 따로 살아서 패널을 닫았다 열어도 이어진다.
// 프로그램은 첫 말에 띄우고 대화 동안 켜 둔다. 그래서 에디터 연결과 "지난번 뒤로 바뀐 것"이
// 이어지고 앞 글을 다시 보내지 않는다. 프로그램이 끝났으면 다음 말에 같은 대화로 다시 띄운다.
//
// 게임 스레드 전용이다. link는 이 객체보다 오래 산다.
//
// 사용 예:
//   AgentChat chat(allocator, link, AgentChat::Prepare::CreateRaw(this, &Service::PrepareChat));
//   (void)chat.Send("Put a lamp above the crate");
//   chat.Update();   // 프레임마다. Revision이 바뀌면 화면을 고친다
class AgentChat final {
public:
    // 띄울 명령을 채운다. session이 비지 않으면 그 대화를 잇는다.
    using Prepare = Delegate<AgentChatProblem(StringView session, AgentChatCommand& command)>;

    // 넘으면 오래된 것부터 화면에서 뺀다. 에이전트는 그 말을 여전히 기억한다.
    static constexpr usize MaxEntries = 300;

    AgentChat(Allocator& allocator, AgentChatLink& link, Prepare&& prepare) noexcept;
    ~AgentChat() noexcept;
    AgentChat(const AgentChat&) = delete;
    AgentChat& operator=(const AgentChat&) = delete;

    // 사용자의 말을 보낸다. 답을 기다리는 중이거나 빈 말이거나 시작할 수 없으면 대화에 넣지 않고
    // 거짓이다. 시작할 수 없는 까닭은 Problem이다.
    bool Send(StringView text) noexcept;
    // 답을 그만 받는다. 대화는 남고 다음 말이 이어진다. 그만하라는 말을 받는 에이전트는 하던 일을
    // 정리하고 끝내므로 잠시 더 기다린다. 한 번 더 부르면 바로 프로그램을 끝낸다.
    void Stop() noexcept;
    // 프로그램을 바로 끝낸다. 대화는 남고 다음 말이 이어진다.
    void EndNow() noexcept;
    // 새 대화를 시작한다. 보이던 것을 모두 지운다. 에이전트를 바꿀 때도 부른다.
    void Clear() noexcept;
    // Request에 option번째로 답한다. 기다리는 것이 없으면 아무것도 하지 않는다.
    void Answer(usize option) noexcept;
    // 온 사건을 처리한다.
    void Update() noexcept;

    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // 그만하라고 말하고 에이전트가 끝내기를 기다리는 중인지다.
    bool IsStopping() const noexcept {
        return stopping_;
    }

    // 모델에 다시 묻는 중인지다.
    bool IsRetrying() const noexcept {
        return retrying_;
    }

    // 사용자가 답해야 할 허락이다. 없으면 nullptr이다. 다음 멤버 호출까지 유효하다.
    const AgentChatRequest* Request() const noexcept {
        return requests_.IsEmpty() ? nullptr : &requests_[0];
    }

    AgentChatProblem Problem() const noexcept {
        return problem_;
    }

    Span<const AgentChatEntry> Entries() const noexcept {
        return entries_.View();
    }

    // 마지막 차례의 토큰 수다. 에이전트가 알리지 않으면 0이다.
    const AgentChatTokens& LastTokens() const noexcept {
        return tokens_;
    }

    // 보이는 것이 바뀔 때마다 커진다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    bool StartProgram() noexcept;
    // 거짓이면 프로그램을 끝냈으므로 남은 줄을 버린다.
    bool ReadLine(StringView line) noexcept;
    // 보낼 것이 있으면 보낸다.
    bool Post(const StringBuilderBase& lines, const Result<void>& written) noexcept;
    void Apply(AgentChatSignal& signal) noexcept;
    void Finish(const AgentChatSignal& signal) noexcept;
    void EndTurn() noexcept;
    void EndProgram(StringView reason) noexcept;
    AgentChatEntry* Add(AgentChatEntryKind kind, StringView text,
                        AgentChatFault fault = AgentChatFault::None) noexcept;
    // 쓰는 중인 답이다. 없으면 nullptr이다.
    AgentChatEntry* OpenAnswer() noexcept;

    Allocator& allocator_;
    AgentChatLink& link_;
    Prepare prepare_;
    AgentChatClaudeDialect claude_;
    AgentChatAcpDialect acp_;
    // 지금 프로그램이 쓰는 규격이다(claude_나 acp_).
    AgentChatDialect* dialect_;
    Array<AgentChatEntry> entries_;
    Array<AgentChatRequest> requests_;
    // 사건을 읽는 동안 되쓰는 작업 공간이다.
    Array<AgentChatLinkEvent> events_;
    Array<AgentChatSignal> signals_;
    String session_;
    AgentChatTokens tokens_{};
    AgentChatProblem problem_ = AgentChatProblem::None;
    uint64 lastNumber_ = 0;
    uint64 openAnswer_ = 0; // 쓰는 중인 답의 번호(0이면 없음)
    uint64 revision_ = 1;
    bool waiting_ = false;
    bool stopping_ = false;
    bool retrying_ = false;
    // 지금 프로그램이 대화 ID를 알렸는지다.
    bool started_ = false;
};

} // namespace rocks::editor
