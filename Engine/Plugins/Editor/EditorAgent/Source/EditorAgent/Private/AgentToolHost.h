#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에이전트에게 보이는 도구 하나다. 글은 모두 에이전트가 매 세션 읽으므로 짧게 쓴다.
struct AgentTool {
    StringView name;
    StringView description;
    StringView schema; // 인자의 JSON Schema다(JSON 객체 원문)
    bool readOnly = false;
};

enum class AgentCallStatus : uint8 {
    Done,       // out이 결과다
    Failed,     // out이 까닭이다. 에이전트가 읽고 고쳐 다시 부를 수 있다
    UnknownTool // 그 이름의 도구가 없다
};

// 프로토콜이 부르는 도구 모음이다. 게임 스레드에서만 부른다.
class AgentToolHost {
public:
    virtual Span<const AgentTool> Tools() const noexcept = 0;
    // 연결 처음에 에이전트에게 주는 글이다: 쓰는 법과 지금 에디터 상태.
    virtual void WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept = 0;
    // name 도구를 부른다. arguments는 객체이거나 없는 값이다.
    virtual AgentCallStatus Call(uint64 connection, StringView name, JsonValue arguments,
                                 StringBuilderBase& out) noexcept = 0;

protected:
    ~AgentToolHost() = default;
};

} // namespace rocks::editor
