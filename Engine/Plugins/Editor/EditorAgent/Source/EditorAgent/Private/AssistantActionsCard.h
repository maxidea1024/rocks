#pragma once

#include "AssistantBlock.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

class AssistantCard;
class AssistantToolRow;

// 이어진 도구 부름을 묶은 카드다. 일하는 동안에는 펼치고 끝나면 접는다. 사용자가 손댄 카드는
// 그대로 둔다. 접기는 첫 항목에 적는다(AgentChatEntry::cardFold).
class AssistantActionsCard final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantActionsCard, AssistantBlock)

public:
    // first부터 이어진 Tool 항목들이다. 뒤에 더 붙으면 Refresh가 줄을 더한다.
    AssistantActionsCard(Allocator& allocator, AssistantView& view, uint64 first) noexcept;
    ~AssistantActionsCard() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    uint64 first_;
    SharedPtr<AssistantCard> card_;
    Array<SharedPtr<AssistantToolRow>> rows_;
};

} // namespace rocks::editor
