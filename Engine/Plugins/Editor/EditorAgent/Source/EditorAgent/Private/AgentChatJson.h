#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 에이전트의 JSON에서 값을 꺼내는 함수다. 없거나 종류가 다르면 빈 값이다(판이 오르며 바뀐다).
namespace rocks::editor {

StringView AgentChatTextOf(JsonValue value) noexcept;
bool AgentChatFlagOf(JsonValue value) noexcept;
uint64 AgentChatCountOf(JsonValue value) noexcept;
// 사람이 읽을 JSON 글이다. 글 하나면 따옴표 없이 그 글이다. 실패는 할당 오류다.
Result<void> AgentChatWriteShown(JsonValue value, String& out) noexcept;
// 규격에 되돌려 줄 JSON 그대로다.
Result<void> AgentChatWriteExact(JsonValue value, String& out) noexcept;
// 이름 붙은 값 하나를 쓴다. 첫 오류는 JsonWriter가 기억했다가 Finish로 돌려준다.
void AgentChatPut(JsonWriter& json, StringView key, StringView value) noexcept;
void AgentChatPutFlag(JsonWriter& json, StringView key, bool value) noexcept;
void AgentChatPutCount(JsonWriter& json, StringView key, uint64 value) noexcept;
// 이름 붙은 객체를 연다. 부른 쪽이 EndObject로 닫는다.
void AgentChatOpenObject(JsonWriter& json, StringView key) noexcept;

} // namespace rocks::editor
