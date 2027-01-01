#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 도구가 하는 일이다. 어떤 문에서 부를 수 있는지를 정한다(AgentChatGate).
enum class AgentToolEffect : uint8 {
    Reads,  // 아무것도 바꾸지 않는다
    Shows,  // 사용자의 화면만 바꾼다(선택)
    Changes // 레벨을 바꾼다
};

// 에이전트에게 보이는 도구 하나다. 글은 모두 에이전트가 매 세션 읽으므로 짧게 쓴다.
struct AgentTool {
    StringView name;
    StringView description;
    StringView schema; // 인자의 JSON Schema다(JSON 객체 원문)
    AgentToolEffect effect = AgentToolEffect::Reads;
};

// 도구를 부른 것 하나다.
struct AgentCall {
    // 연결 번호다(AgentEvent).
    uint64 connection = 0;
    // 부름마다 다른 번호다. 늦게 답할 때 이것으로 맞춘다.
    uint64 ticket = 0;
    StringView name;
    // 객체이거나 없는 값이다. 부름이 끝나면 사라진다.
    JsonValue arguments{};
    // 에이전트가 이 부름을 부르는 ID다. 알리지 않으면 비어 있다.
    StringView toolUse{};
    // 이 연결의 대화가 지금 레벨에서 앞서 한 거래다(undo 도구). 이른 것부터다.
    Span<const uint64> done{};
};

enum class AgentCallStatus : uint8 {
    Done,        // out이 결과다
    Failed,      // out이 까닭이다. 에이전트가 읽고 고쳐 다시 부를 수 있다
    UnknownTool, // 그 이름의 도구가 없다
    Deferred     // 답은 나중에 TakeFinished로 온다
};

// 늦게 끝난 부름의 답이다.
struct AgentFinishedCall {
    explicit AgentFinishedCall(Allocator& allocator) noexcept : text(allocator), image(allocator) {
    }

    uint64 ticket = 0;
    bool failed = false;
    String text;
    // PNG 파일의 byte다. 그림이 없으면 비어 있다.
    Array<uint8> image;
};

// 프로토콜이 부르는 도구 모음이다. 게임 스레드에서만 부른다.
class AgentToolHost {
public:
    virtual Span<const AgentTool> Tools() const noexcept = 0;
    // 연결 처음에 에이전트에게 주는 글이다: 쓰는 법과 지금 에디터 상태.
    virtual void WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept = 0;
    virtual AgentCallStatus Call(const AgentCall& call, StringBuilderBase& out) noexcept = 0;
    // 미룬 부름을 에이전트가 거두었다. 그 부름의 답은 더 오지 않는다.
    virtual void Cancel(uint64 ticket) noexcept {
        static_cast<void>(ticket);
    }

    // 이 연결이 어느 대화의 것인지 알린다. 모르는 토큰이면 거짓이고 부른 쪽이 연결을 끊는다.
    virtual bool Identify(uint64 connection, StringView token) noexcept {
        static_cast<void>(connection);
        static_cast<void>(token);
        return false;
    }

protected:
    ~AgentToolHost() = default;
};

} // namespace rocks::editor
