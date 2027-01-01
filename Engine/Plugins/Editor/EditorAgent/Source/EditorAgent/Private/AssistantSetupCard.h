#pragma once

#include "AgentChatSession.h"
#include "AssistantActions.h"
#include "AssistantParts.h"

#include <Core/Text/String.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

// 말할 수 없는 까닭과 할 수 있는 일이다: 설치하기, 처음 실행하는 프로그램의 허락, 읽기만 하는
// 대화를 이어받기. 입력 칸 위에 보이고, 말할 수 있게 되면 사라진다.
class AssistantSetupCard final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantSetupCard, Frame)

public:
    // 이 카드의 단추가 창에 시키는 일이다.
    struct Buttons {
        // 보인 프로그램을 이 프로젝트에서 실행하게 하고 쓰던 말을 보낸다.
        Delegate<void()> allow;
        // 다시 찾아본다.
        Delegate<void()> check;
        // 다른 에디터가 놓은 대화를 이 에디터가 맡는다.
        Delegate<void()> takeOver;
        // 지금 고른 에이전트가 이 대화를 잇는다.
        Delegate<void()> adopt;
    };

    AssistantSetupCard(Allocator& allocator, AssistantParts& parts, AssistantActions& actions,
                       Buttons&& buttons) noexcept;
    ~AssistantSetupCard() noexcept override;

    Result<void> Build() noexcept;

    struct Shown {
        AgentChatProblem problem = AgentChatProblem::None;
        AgentChatAccess access = AgentChatAccess::Open;
        // 대화의 에이전트와, 지금 고른 에이전트다.
        StringView agent;
        StringView chosen;
        // 실행하려는 프로그램(인자까지)이나 설치하는 명령이다.
        StringView detail;
        // 프로그램을 띄울 폴더다.
        StringView folder;
        // 대화의 에이전트를 띄우는 명령줄이다. 비면 Claude Code다.
        StringView command;
    };

    // 같은 것이면 아무 일도 없다.
    Result<void> Refresh(const Shown& shown) noexcept;

private:
    void Fill(const Shown& shown) noexcept;
    // 프로그램을 찾아본 곳이다. 설치했는데도 찾지 못하는 까닭을 사용자가 알 수 있다.
    void AddPlaces(StringView command) noexcept;

    AssistantParts& parts_;
    AssistantActions& actions_;
    Buttons buttons_;
    AgentChatProblem problem_ = AgentChatProblem::None;
    AgentChatAccess access_ = AgentChatAccess::Open;
    String agent_;
    String detail_;
    SharedPtr<ui::VerticalStack> content_;
};

} // namespace rocks::editor
