#pragma once

#include "AgentChatOption.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 레벨을 고치기 전에 물을지 고르는 선택이다. 모드의 뜻을 에디터가 모르는 에이전트(ACP)의 대화에
// 에디터가 더한다. 에이전트에게는 전하지 않는다.
struct AgentChatLevelEdits {
    static constexpr StringView Option = "rocks.levelEdits";

    static constexpr StringView Ask = "ask";
    static constexpr StringView Allow = "allow"; // 실행 취소할 수 있다
};

// 선택을 options 끝에 둔다. 같은 ID가 이미 있으면 대신한다. 실패는 할당 오류다.
Result<void> AddAgentChatLevelEdits(StringView current, Array<AgentChatOption>& options) noexcept;

} // namespace rocks::editor
