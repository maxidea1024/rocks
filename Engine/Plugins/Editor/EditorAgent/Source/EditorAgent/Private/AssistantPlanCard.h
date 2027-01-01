#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

class AssistantCard;

// 에이전트가 세운 할 일 목록이다. 진행에 따라 표시가 바뀐다.
class AssistantPlanCard final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantPlanCard, AssistantBlock)

public:
    AssistantPlanCard(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantPlanCard() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    uint64 entry_;
    SharedPtr<AssistantCard> card_;
    SharedPtr<ui::Frame> steps_;
};

} // namespace rocks::editor
