#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

class AssistantCard;

// 끝난 차례가 레벨과 파일에 한 일이다. 이미 적용되어 있다. Undo는 레벨의 것을, Revert는 파일
// 하나를 되돌린다.
class AssistantChangesCard final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantChangesCard, AssistantBlock)

public:
    AssistantChangesCard(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantChangesCard() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    void FillBody(const AgentChatEntry& entry) noexcept;
    void FillFoot(const AgentChatEntry& entry) noexcept;
    void AddLevel(const AgentChatEntry& entry, const SharedPtr<ui::VerticalStack>& list) noexcept;
    void AddFiles(const AgentChatEntry& entry, const SharedPtr<ui::VerticalStack>& list) noexcept;

    uint64 entry_;
    SharedPtr<AssistantCard> card_;
    SharedPtr<ui::Frame> body_;
    SharedPtr<ui::Frame> foot_;
};

} // namespace rocks::editor
