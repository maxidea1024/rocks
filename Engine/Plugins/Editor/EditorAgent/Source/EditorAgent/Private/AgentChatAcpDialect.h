#pragma once

#include "AgentChatDialect.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// Agent Client Protocol 1판이다(JSON-RPC 2.0, 한 줄에 하나). 여러 에이전트가 함께 지원하므로 Claude
// Code가 아닌 것은 모두 이것으로 말한다. 에디터는 파일과 터미널을 대신 다뤄 주지 않는다고 알리고,
// 레벨 도구는 MCP 서버(RocksAgent)로 넘긴다.
//
// 이런 에이전트는 파일을 쓰고 명령을 실행하는 자기 도구가 있다. 허락을 물으면 늘 사용자에게
// 넘기고 대신 답하지 않는다.
//
// 차례: initialize → session/new 또는 session/resume → session/prompt. 준비되기 전에 한 말은 들고
// 있다가 보낸다.
class AgentChatAcpDialect final : public AgentChatDialect {
public:
    explicit AgentChatAcpDialect(Allocator& allocator) noexcept;

    Result<void> Open(const AgentChatCommand& command, StringBuilderBase& out) noexcept override;
    Result<void> Say(StringView text, StringBuilderBase& out) noexcept override;
    Result<void> Read(StringView line, Array<AgentChatSignal>& signals,
                      StringBuilderBase& out) noexcept override;
    Result<void> Answer(usize option, StringBuilderBase& out) noexcept override;
    bool Cancel(StringBuilderBase& out) noexcept override;

private:
    enum class Phase : uint8 {
        Closed,
        Greeting, // initialize의 답을 기다린다
        Resuming, // session/resume의 답을 기다린다
        Creating, // session/new의 답을 기다린다
        Ready
    };

    // 사용자의 답을 기다리는 허락 하나다. id는 되돌려 줄 JSON 그대로다.
    struct Request {
        explicit Request(Allocator& allocator) noexcept : id(allocator), options(allocator) {
        }

        String id;
        Array<String> options;
    };

    // 요청의 머리("params":까지)와 꼬리를 쓴다. 사이에 params 값을 쓴다.
    void BeginRequest(JsonWriter& json, StringView method) noexcept;
    static Result<void> EndMessage(JsonWriter& json) noexcept;
    Result<void> Greet(StringBuilderBase& out) noexcept;
    Result<void> OpenSession(Phase phase, StringBuilderBase& out) noexcept;
    Result<void> Prompt(StringView text, StringBuilderBase& out) noexcept;
    static Result<void> Reply(const Request& request, StringView option,
                              StringBuilderBase& out) noexcept;
    Result<void> RefuseMethod(JsonValue id, StringBuilderBase& out) noexcept;

    Result<void> ReadAnswer(JsonValue root, AgentChatSignalWriter& signals,
                            StringBuilderBase& out) noexcept;
    Result<void> ReadGreeting(JsonValue result, AgentChatSignalWriter& signals,
                              StringBuilderBase& out) noexcept;
    Result<void> ReadSession(JsonValue result, AgentChatSignalWriter& signals,
                             StringBuilderBase& out) noexcept;
    Result<void> ReadStop(JsonValue result, AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadError(JsonValue error, AgentChatSignalWriter& signals,
                           StringBuilderBase& out) noexcept;
    Result<void> ReadUpdate(JsonValue update, AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadPermission(JsonValue root, AgentChatSignalWriter& signals,
                                StringBuilderBase& out) noexcept;

    Allocator& allocator_;
    JsonDocument json_; // 되쓰는 작업 공간이다
    Phase phase_ = Phase::Closed;
    uint64 lastId_ = 0;
    // 답을 기다리는 요청의 번호다. 차례대로만 보내므로 하나다. 0이면 없다.
    uint64 awaited_ = 0;
    uint32 editorProcess_ = 0;
    String bridge_;
    String directory_;
    String session_;
    // 준비되면 보낼 말이다.
    String queued_;
    Array<Request> requests_;
};

} // namespace rocks::editor
