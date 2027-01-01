#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 사용자의 말이다. 오른쪽에 붙고 폭은 AssistantStyle::BubbleShare까지만 쓴다. 올리면 왼쪽 빈 곳에
// Copy와 Edit가 나온다.
class AssistantBubble final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantBubble, AssistantBlock)

public:
    AssistantBubble(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantBubble() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;
    Result<void> CollectSaid(Array<AssistantSaid::Part>& out) const noexcept override;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    void OnFocusWithinChanged(uint32 user, bool within) noexcept override;

private:
    // 폭 width에서 말풍선의 크기다.
    Vec2 BubbleSize(float width) noexcept;
    void ShowTools() noexcept;

    uint64 entry_;
    String text_;
    SharedPtr<ui::RichText> shown_;
    SharedPtr<ui::VerticalStack> content_;
    SharedPtr<ui::Frame> bubble_;
    SharedPtr<ui::HorizontalStack> tools_;
    float arrangedHeight_ = 0;
    uint32 hovers_ = 0;
    uint32 focuses_ = 0;
    bool filled_ = false;
};

} // namespace rocks::editor
