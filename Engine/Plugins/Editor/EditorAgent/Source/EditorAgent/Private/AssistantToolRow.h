#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 도구 부름 하나의 줄이다. 누르면 도구의 이름, 입력, 결과, 바꾼 파일을 펼친다. 실패한 줄은 접혀
// 있어도 까닭의 첫 줄을 보인다.
class AssistantToolRow final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantToolRow, AssistantBlock)

public:
    AssistantToolRow(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantToolRow() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

private:
    // 에이전트가 본 그림이다. 접혀 있어도 보인다.
    void ShowPicture(const AgentChatEntry& entry) noexcept;
    void FillDetails(const AgentChatEntry& entry) noexcept;

    uint64 entry_;
    Optional<uint32> shown_;
    bool open_ = false;
    String input_;
    String output_;
    String activity_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::Button> head_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::Element> spinner_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::TextLabel> time_;
    SharedPtr<ui::Frame> chevron_;
    SharedPtr<ui::Frame> failure_;
    SharedPtr<ui::TextLabel> failureText_;
    SharedPtr<ui::Frame> picture_;
    SharedPtr<ui::Frame> details_;
};

} // namespace rocks::editor
