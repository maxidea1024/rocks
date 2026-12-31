#pragma once

#include "AgentChat.h"
#include "AgentChatMode.h"
#include "AgentChatSession.h"

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 대화의 자료를 Assistant 창의 글과 아이콘으로 바꾼다. 상태는 없다.
struct AssistantText {
    struct Mark {
        ui::VectorImageKey icon{};
        ui::ColorRef color{};
    };

    // 도구가 한 일이다("Change 12 objects", "Edit Door.ts"). 에이전트가 지은 글이 있으면 그것이다.
    static Text ToolTitle(const AgentChatTool& tool) noexcept;
    // 도구의 원래 이름이다. 펼친 줄에 보인다.
    static Text ToolName(const AgentChatTool& tool) noexcept;
    static Text ToolState(AgentChatToolState state) noexcept;
    // 도는 중이면 icon이 비어 있다. 부른 쪽이 도는 표시를 그린다.
    static Mark ToolMark(AgentChatToolState state) noexcept;
    // 실패한 까닭의 첫 줄이다.
    static StringView FailureLine(const AgentChatTool& tool) noexcept;

    // "<1s", "42s", "3m 05s". started가 0이면 비어 있다.
    static Text Duration(uint64 started, uint64 ended) noexcept;
    // 답의 시계 툴팁이다: 때, 걸린 시간, 토큰 수.
    static Text TurnDetails(const AgentChatTurn& turn) noexcept;

    static Text Problem(AgentChatProblem problem) noexcept;
    static Text Access(AgentChatAccess access, StringView agent) noexcept;
    // Notice 항목의 제목과 내용이다. 내용은 에이전트가 말한 까닭이라 비어 있을 수 있다.
    static Text FaultTitle(const AgentChatEntry& entry, StringView agent) noexcept;
    static Text FaultHelp(const AgentChatEntry& entry, StringView agent) noexcept;

    static Text OptionName(const AgentChatOption& option) noexcept;
    static Text ChoiceName(const AgentChatOption& option, const AgentChatChoice& choice) noexcept;
    // 선택 단추의 툴팁이다.
    static Text OptionNote(const AgentChatOption& option) noexcept;
    static Text ChoiceNote(const AgentChatOption& option, const AgentChatChoice& choice) noexcept;
    static ui::VectorImageKey OptionIcon(AgentChatOptionKind kind) noexcept;

    static Text RequestTitle(const AgentChatRequest& request, StringView agent) noexcept;
    static Text AnswerName(const AgentChatRequest& request, const AgentChatAnswer& answer) noexcept;

    // 끝난 물음에 어떻게 답했는지다. title과 note는 부른 쪽이 따로 보인다.
    static Text Decision(const AgentChatDecision& decision) noexcept;
    static Mark DecisionMark(AgentChatOutcome outcome) noexcept;
    // 보내는 단추가 꺼진 까닭이다.
    static Text MayNotSend() noexcept;

    static Text ChatTitle(const AgentChatSession& chat) noexcept;
    static ui::VectorImageKey AttachmentIcon(AgentChatAttachmentKind kind) noexcept;
};

} // namespace rocks::editor
