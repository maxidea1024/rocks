#pragma once

#include "AgentChatRecord.h"

#include <Core/Time/DateTime.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 대화 목록의 묶음이다. 보이는 순서대로다.
enum class AssistantChatGroup : uint8 {
    Pinned,
    Today,
    Yesterday,
    Week,
    Month,
    Older
};

// 이 PC의 날짜로 묶는다. now와 record의 때는 UTC다. 시계가 뒤로 가 앞날에 쓴 것이 되면 Today다.
AssistantChatGroup AssistantChatGroupOf(const AgentChatRecord& record, DateTime now) noexcept;
Text AssistantChatGroupName(AssistantChatGroup group) noexcept;

} // namespace rocks::editor
