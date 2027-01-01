#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

class Allocator;
class JsonValue;
class StringBuilderBase;

} // namespace rocks

namespace rocks::editor {

// 도구에 온 인자가 그 도구의 schema에 맞는지 본다. 모르는 이름이나 다른 형을 넘겨 버리면
// 에이전트는 시킨 대로 됐다고 여기므로, 틀린 자리와 쓸 수 있는 것을 out에 적고 거짓을 돌려준다.
//
//   if (!CheckAgentArguments(allocator, tool.schema, call.arguments, out)) {
//       return AgentCallStatus::Failed; // ops[1]: no argument "position"; use op, id, at, …
//   }
//
// schema는 properties, type, enum, items만 읽는다. null은 없는 것과 같다. 빠진 인자는 도구가
// 말한다.
bool CheckAgentArguments(Allocator& allocator, StringView schema, JsonValue arguments,
                         StringBuilderBase& out) noexcept;

} // namespace rocks::editor
