#pragma once

#include "AgentChatClaudeModel.h"
#include "AgentChatDialect.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// Claude Code의 stream-json이다. 대화 말고도 control_request로 모델과 모드를 바꾸고, 도구의 허락을
// can_use_tool로 물어 온다.
//
// 모드는 에디터가 정한다(AgentChatMode). Manual, Edit level, Accept edits는 프로그램에는 모두
// 기본 모드다. 레벨을 고칠지는 에디터의 문이, 파일의 물음에는 AgentChat이 답하기 때문이다.
class AgentChatClaudeDialect final : public AgentChatDialect {
public:
    explicit AgentChatClaudeDialect(Allocator& allocator) noexcept;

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
        return true;
    }

    bool CanResume() const noexcept override {
        return true;
    }

private:
    enum class Call : uint8 {
        Greet,
        // 지금 모델과 노력을 묻는다. option이 비지 않으면 그 선택을 바꾼 뒤다.
        Settings,
        Choose,
        Title,
        Interrupt
    };

    struct Sent {
        explicit Sent(Allocator& allocator) noexcept : option(allocator), value(allocator) {
        }

        uint64 id = 0;
        Call call = Call::Greet;
        String option;
        String value;
    };

    // 답을 기다리는 can_use_tool이다. 답할 때 받은 JSON을 그대로 돌려준다.
    struct Asked {
        explicit Asked(Allocator& allocator) noexcept
            : key(allocator), input(allocator), rules(allocator) {
        }

        String key;
        String input;
        // "이 대화 동안 허용"으로 더할 규칙(addRules의 rules)이다. 비면 없다.
        String rules;
    };

    // control_request의 머리("request":{"subtype":subtype까지)를 쓰고 표에 적는다.
    Result<void> BeginControl(Call call, StringView subtype, JsonWriter& json) noexcept;
    static Result<void> EndControl(JsonWriter& json) noexcept;
    Result<void> AskSettings(StringView option, StringBuilderBase& out) noexcept;

    Result<void> ReadReply(JsonValue response, AgentChatSignalWriter& signals,
                           StringBuilderBase& out) noexcept;
    Result<void> ReadSettings(const Sent& sent, JsonValue settings,
                              AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadRequest(JsonValue root, AgentChatSignalWriter& signals,
                             StringBuilderBase& out) noexcept;
    Result<void> ReadInit(JsonValue root, AgentChatSignalWriter& signals) noexcept;
    Result<void> ReadFinish(JsonValue root, AgentChatSignalWriter& signals) noexcept;
    Result<void> PutOptions(AgentChatSignalWriter& signals) noexcept;
    const AgentChatClaudeModel* Model() const noexcept;

    Allocator& allocator_;
    JsonDocument json_; // 되쓰는 작업 공간이다
    uint64 lastId_ = 0;
    Array<Sent> sent_;
    Array<Asked> asked_;
    Array<AgentChatClaudeModel> models_;
    String mode_;
    String model_;
    String effort_;
    // 마지막 모델 호출이 읽은 토큰과 쓴 토큰의 합이다. 문맥이 얼마나 찼는지다.
    uint64 contextUsed_ = 0;
    // 모델 대신 온 오류의 이름이다(authentication_failed 등). 뒤에 진짜 말이 오면 비운다.
    String failure_;
    bool ready_ = false;
    bool initialized_ = false;
    bool answering_ = false;
    bool cancelling_ = false;
};

} // namespace rocks::editor
