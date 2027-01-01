#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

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
    Result<void> CollectSaid(Array<AssistantSaid::Part>& out) const noexcept override;

private:
    void ShowRetry() noexcept;
    void ShowLink() noexcept;

    uint64 entry_;
    // Try Again이다. 보낼 수 없는 동안 꺼진다.
    SharedPtr<ui::Element> retry_;
    // Reconnect다. 잇는 동안과 이어진 뒤에는 꺼지고 그 상태를 말한다.
    SharedPtr<ui::Button> reconnect_;
    SharedPtr<ui::TextLabel> reconnectText_;
    // 에이전트의 말이다. 없으면 nullptr이다.
    SharedPtr<ui::RichText> said_;
    // 로그인하는 명령이다.
    String signIn_{view_.parts.GetAllocator()};
    bool filled_ = false;
};

} // namespace rocks::editor
