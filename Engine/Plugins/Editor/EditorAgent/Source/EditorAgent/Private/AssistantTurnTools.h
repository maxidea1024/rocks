#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

// 끝난 차례 아래의 단추들이다: Copy, Retry, 시계. 시계에 올리면 때와 걸린 시간, 토큰 수가 나온다.
class AssistantTurnTools final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantTurnTools, AssistantBlock)

public:
    AssistantTurnTools(Allocator& allocator, AssistantView& view, uint64 turn) noexcept
        : AssistantBlock(allocator, view), turn_(turn) {
    }

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;
    float Outdent() const noexcept override;

private:
    void ShowRetry() noexcept;

    uint64 turn_;
    // 다시 보내는 단추다. 보낼 수 없는 동안 꺼진다.
    SharedPtr<ui::Element> retry_;
    bool filled_ = false;
};

} // namespace rocks::editor
