#pragma once

#include "AssistantBlock.h"

namespace rocks::editor {

// 끝난 물음의 기록이다: 무엇을 물었고 사용자가 어떻게 답했는지. 도구가 물은 것은 그 도구의 줄에
// 보이므로 여기에 오지 않는다.
class AssistantDecisionRow final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantDecisionRow, AssistantBlock)

public:
    AssistantDecisionRow(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
        : AssistantBlock(allocator, view), entry_(entry) {
    }

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    uint64 entry_;
    bool filled_ = false;
};

} // namespace rocks::editor
