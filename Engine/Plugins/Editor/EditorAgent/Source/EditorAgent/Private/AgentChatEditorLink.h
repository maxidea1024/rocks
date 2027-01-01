#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 대화의 프로그램이 에디터의 레벨 도구에 이어졌는지다.
enum class AgentChatEditorLink : uint8 {
    None,
    Connecting, // 사용자가 다시 잇게 해서 기다린다
    Connected
};

} // namespace rocks::editor
