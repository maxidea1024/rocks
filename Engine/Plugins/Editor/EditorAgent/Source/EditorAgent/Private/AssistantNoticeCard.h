#pragma once

#include "AssistantBlock.h"

namespace rocks::editor {

// 문제를 알리는 카드다. 까닭, 에이전트가 한 말, 할 수 있는 일의 단추가 있다.
class AssistantNoticeCard final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantNoticeCard, AssistantBlock)

public:
    AssistantNoticeCard(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
        : AssistantBlock(allocator, view), entry_(entry) {
    }

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    uint64 entry_;
    bool filled_ = false;
};

} // namespace rocks::editor
