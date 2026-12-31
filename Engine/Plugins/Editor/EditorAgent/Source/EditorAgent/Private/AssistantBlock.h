#pragma once

#include "AgentChat.h"
#include "AssistantActions.h"
#include "AssistantParts.h"
#include "AssistantSaid.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

// 대화의 요소들이 함께 쓰는 것이다. 창이 가지고 있고 요소보다 오래 산다.
struct AssistantView {
    AssistantParts& parts;
    AssistantActions& actions;
    // 지금 대화의 에이전트 이름이다. 대화를 바꾸면 요소를 모두 다시 만든다.
    StringView agent;
};

// 대화에 세로로 쌓이는 덩어리 하나다. 대화의 항목 하나나 이어진 여럿을 보인다.
class AssistantBlock : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantBlock, Frame)

public:
    AssistantBlock(Allocator& allocator, AssistantView& view) noexcept
        : Frame(allocator), view_(view) {
    }

    // 처음 한 번 부른다. 이어서 Refresh를 부른다.
    virtual Result<void> Build() noexcept = 0;
    // 바뀐 것만 고친다. 바뀐 것이 없으면 아무 일도 없다.
    virtual Result<void> Refresh(const AgentChat& chat) noexcept = 0;

    // 찾을 수 있는 글이면(AssistantSaid::IsSaid) 그 조각들을 보이는 순서로 더한다. 조각들의 글은
    // AssistantSaid::Write가 쓰는 것과 같다. 다음 Refresh까지 유효하다.
    virtual Result<void> CollectSaid(Array<AssistantSaid::Part>&) const noexcept {
        return Result<void>::Success();
    }

    // 본문의 왼쪽 끝보다 이만큼 왼쪽에서 시작한다. 첫 아이콘이 단추의 바탕 안쪽에 있는 덩어리가
    // 아이콘의 그림을 글의 왼쪽 끝에 맞출 때 쓴다. 대화의 여백(ChatMargin)을 넘지 않는다.
    virtual float Outdent() const noexcept {
        return 0;
    }

protected:
    AssistantView& view_;
};

} // namespace rocks::editor
