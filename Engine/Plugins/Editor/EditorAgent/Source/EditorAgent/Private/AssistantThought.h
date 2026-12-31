#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

// 에이전트의 생각이다. 한 줄로 접어 보이고, 끝나면 걸린 시간이 붙는다.
class AssistantThought final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantThought, AssistantBlock)

public:
    AssistantThought(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantThought() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;
    float Outdent() const noexcept override;

private:
    uint64 entry_;
    Optional<uint32> shown_;
    bool open_ = false;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::Button> head_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::Element> spinner_;
    SharedPtr<ui::Frame> chevron_;
    SharedPtr<ui::Frame> body_;
    SharedPtr<ui::RichText> text_;
};

} // namespace rocks::editor
