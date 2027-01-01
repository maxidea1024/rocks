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
    // 도구가 많으면 최근 것만 요소로 만든다.
    static constexpr usize MaxRows = 12;

    SharedPtr<ui::Element> MakeEarlier() noexcept;
    // rows_가 first부터의 줄이 되게 한다. 앞에 더할 것이 있으면 모두 다시 만든다.
    void DropRowsBefore(uint64 first) noexcept;

    uint64 first_;
    // 사용자가 앞의 것도 펼쳤다. 화면에서 멀어져 버려지면 다시 접힌다.
    bool showsAll_ = false;
    SharedPtr<AssistantCard> card_;
    // 앞에 숨긴 줄의 수를 말하는 단추다.
    SharedPtr<ui::Element> earlier_;
    SharedPtr<ui::TextLabel> earlierText_;
    Array<SharedPtr<AssistantToolRow>> rows_;
};

} // namespace rocks::editor
