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
// 차례: initialize → session/new 또는 session/resume → (Ready) → session/prompt.
class AgentChatAcpDialect final : public AgentChatDialect {
public:
    explicit AgentChatAcpDialect(Allocator& allocator) noexcept;

    Result<void> Open(const AgentChatCommand& command, StringBuilderBase& out) noexcept override;
    Result<void> Say(const AgentChatSay& say, StringBuilderBase& out) noexcept override;
    Result<void> Read(StringView line, Array<AgentChatSignal>& signals,
                      StringBuilderBase& out) noexcept override;
    Result<void> Answer(const AgentChatRequest& request, const AgentChatAnswer* answer,
                        StringView note, StringBuilderBase& out) noexcept override;
    Result<void> Choose(StringView option, StringView value,
                        StringBuilderBase& out) noexcept override;
    Result<void> NameChat(StringView about, StringBuilderBase& out) noexcept override;
    bool Cancel(StringBuilderBase& out) noexcept override;

    bool TakesImages() const noexcept override {
        return takesImages_;
    }

    bool CanResume() const noexcept override {
        return resumes_;
    }

private:
    // 우리가 보낸 요청의 종류다. 답은 종류에 맞게 읽는다.
    enum class Call : uint8 {
        Greet,
        Resume,
        Create,
        Prompt,
        Choose
    };

    struct Sent {
        explicit Sent(Allocator& allocator) noexcept : option(allocator), value(allocator) {
        }

        uint64 id = 0;
        Call call = Call::Greet;
        // Choose에서만 쓴다.
        String option;
        String value;
    };

    // 요청의 머리("params":{까지)를 쓰고 표에 적는다. EndMessage가 꼬리를 쓴다.
    Result<void> BeginRequest(Call call, StringView method, JsonWriter& json) noexcept;
    static Result<void> EndMessage(JsonWriter& json) noexcept;
    Result<void> OpenSession(Call call, StringBuilderBase& out) noexcept;
    static Result<void> Reply(StringView id, StringView option, StringBuilderBase& out) noexcept;
    static Result<void> RefuseMethod(JsonValue id, StringBuilderBase& out) noexcept;
    // id의 요청을 표에서 꺼낸다. 없으면 거짓이다.
    bool TakeSent(JsonValue id, Sent& sent) noexcept;
    bool IsAsked(StringView key) const noexcept;
    void ForgetAsked(StringView key) noexcept;
    // 아직 답하지 않은 물음을 거뒀다고 알린다.
    Result<void> Withdraw(AgentChatSignalWriter& signals) noexcept;

    Result<void> ReadReply(JsonValue root, AgentChatSignalWriter& signals,
                           StringBuilderBase& out) noexcept;
    Result<void> ReadGreeting(JsonValue result, AgentChatSignalWriter& signals,
                              StringBuilderBase& out) noexcept;
    Result<void> ReadSession(JsonValue result, AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadStop(JsonValue result, AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadError(const Sent& sent, JsonValue error, AgentChatSignalWriter& signals,
                           StringBuilderBase& out) noexcept;
    Result<void> ReadUpdate(JsonValue update, AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadPermission(JsonValue root, AgentChatSignalWriter& signals,
                                StringBuilderBase& out) noexcept;
    Result<void> ReadChosen(const Sent& sent, JsonValue result,
                            AgentChatSignalWriter& signals) noexcept;
    Result<void> PutOptions(AgentChatSignalWriter& signals) noexcept;

    Allocator& allocator_;
    JsonDocument json_; // 되쓰는 작업 공간이다
    uint64 lastId_ = 0;
    // 답을 기다리는 요청이다.
    Array<Sent> sent_;
    // 사용자의 답을 기다리는 물음의 id다(받은 JSON 그대로).
    Array<String> asked_;
    // 지금 고를 수 있는 것이다.
    Array<AgentChatOption> options_;
    uint32 editorProcess_ = 0;
    String bridge_;
    String directory_;
    String token_;
    String session_;
    bool ready_ = false;
    bool prompting_ = false;
    bool takesImages_ = false;
    bool resumes_ = false;
    // session/resume이 아니라 session/load만 있는 에이전트다. 그때는 지난 말이 다시 온다.
    bool loads_ = false;
    bool replaying_ = false;
    // configOptions를 준다. 거짓이면 옛 modes와 models다.
    bool configures_ = false;
};

} // namespace rocks::editor
