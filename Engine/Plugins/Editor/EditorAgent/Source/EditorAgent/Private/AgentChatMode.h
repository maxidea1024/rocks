#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에디터가 정하는 모드의 값이다. Claude Code의 모드 선택은 이 값들이다. 다른 에이전트는 제 모드를
// 따로 알린다.
struct AgentChatMode {
    static constexpr StringView Option = "mode";

    static constexpr StringView Manual = "manual"; // 늘 묻는다
    static constexpr StringView Level = "level";   // 레벨은 묻지 않고 고친다
    static constexpr StringView Files = "files";   // 프로젝트의 글 파일도 묻지 않고 고친다
    static constexpr StringView Plan = "plan";     // 고치지 않고 계획을 세운다
    static constexpr StringView Auto = "auto";     // 언제 물을지 에이전트가 정한다
    static constexpr StringView Bypass = "bypass"; // 아무것도 묻지 않는다
};

} // namespace rocks::editor
