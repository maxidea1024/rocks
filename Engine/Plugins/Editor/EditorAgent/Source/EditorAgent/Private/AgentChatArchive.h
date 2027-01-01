#pragma once

#include "AgentChatEntry.h"
#include "AgentChatOption.h"
#include "AgentChatRecord.h"
#include "AgentChatTurn.h"
#include "AgentChatWaiting.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 대화를 디스크에 적는 형식이다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.8절). 파일을
// 만지지 않고 글만 다룬다. 읽는 글은 믿지 않는다. 모르는 이름은 건너뛰고 없는 값은 기본값이다.
namespace rocks::editor {

// 형식의 판이다. 더 높은 판의 대화는 읽기만 한다.
inline constexpr uint32 AgentChatArchiveVersion = 1;

// 이어 갈 대화의 ID로 쓸 수 있는 글인지다. 명령줄의 인자가 되므로 엄하게 본다.
bool IsAgentChatSessionId(StringView text) noexcept;
// 대화 폴더의 이름인지다.
bool IsAgentChatId(StringView text) noexcept;

// log.jsonl에서 읽은 것이다.
struct AgentChatLog {
    explicit AgentChatLog(Allocator& allocator) noexcept : turns(allocator), entries(allocator) {
    }

    Array<AgentChatTurn> turns;
    Array<AgentChatEntry> entries;
    uint32 version = AgentChatArchiveVersion;
    // 끊기거나 깨진 줄의 수다.
    uint32 lost = 0;
};

// 아래 쓰기 함수는 '\n'으로 끝나는 한 줄을 out에 붙인다. 실패는 할당 오류다.
Result<void> WriteAgentChatHeader(const AgentChatRecord& record, StringBuilderBase& out) noexcept;
Result<void> WriteAgentChatTurn(const AgentChatTurn& turn, StringBuilderBase& out) noexcept;
// keepFiles가 거짓이면 고치기 전 파일의 내용을 적지 않는다(되돌릴 수 없게 된다).
Result<void> WriteAgentChatEntry(const AgentChatEntry& entry, bool keepFiles,
                                 StringBuilderBase& out) noexcept;
// 같은 번호가 다시 나오면 뒤의 것이 앞의 것을 대신한다. 깨진 줄은 세고 건너뛴다. 실패는 할당
// 오류다. 그림은 AgentChatStore가 따로 읽는다.
Result<void> ReadAgentChatLog(StringView text, AgentChatLog& out) noexcept;

// chat.json이다.
Result<void> WriteAgentChatRecord(const AgentChatRecord& record, StringBuilderBase& out) noexcept;
// id는 폴더의 이름이 정하므로 채우지 않는다. JSON이 아니면 CorruptData, 판이 더 높으면
// Unsupported다.
Result<void> ReadAgentChatRecord(StringView text, AgentChatRecord& out) noexcept;

// waiting.json이다. 보내지 못하고 남은 말을 붙인 것까지 적는다.
Result<void> WriteAgentChatWaiting(Span<const AgentChatWaiting> waiting,
                                   StringBuilderBase& out) noexcept;
// JSON이 아니면 CorruptData다.
Result<void> ReadAgentChatWaiting(StringView text, Array<AgentChatWaiting>& out) noexcept;

// 에이전트마다 마지막으로 받은 선택의 목록이다. 새 대화가 목록을 받기 전에 보인다.
struct AgentChatKnownOptions {
    explicit AgentChatKnownOptions(Allocator& allocator) noexcept
        : agent(allocator), options(allocator), picks(allocator) {
    }

    String agent;
    Array<AgentChatOption> options;
    // 사용자가 마지막으로 고른 것이다. 새 대화가 이어받는다.
    Array<AgentChatPick> picks;
};

Result<void> WriteAgentChatOptions(Span<const AgentChatKnownOptions> agents,
                                   StringBuilderBase& out) noexcept;
Result<void> ReadAgentChatOptions(StringView text, Array<AgentChatKnownOptions>& out) noexcept;

} // namespace rocks::editor
