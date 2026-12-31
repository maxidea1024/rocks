#pragma once

#include "AssistantBlock.h"
#include "AssistantStyle.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 도구 부름 하나의 줄이다. 누르면 도구의 이름, 입력, 결과, 바꾼 파일을 펼친다. 실패한 줄은 접혀
// 있어도 까닭의 첫 줄을 보인다.
class AssistantToolRow final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantToolRow, AssistantBlock)

public:
    // 아이콘과 이름 사이다.
    static constexpr float RowGap = 9.0f;
    // 이름이 시작하는 자리다(카드의 안쪽 끝에서).
    static constexpr float TitleLeft = AssistantStyle::CardPadding + AssistantStyle::CardRowIndent +
                                       AssistantStyle::IconSize + RowGap;

    AssistantToolRow(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantToolRow() noexcept override;

    uint64 Entry() const noexcept {
        return entry_;
    }

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;
    // 카드의 마지막 줄인지다. 마지막이면 누를 때의 바탕이 카드의 둥근 모서리를 따른다.
    void SetLast(bool last) noexcept;

private:
    void ShowHead() noexcept;
    // 에이전트가 본 그림이다. 접혀 있어도 보인다.
    void ShowPicture(const AgentChat& chat, const AgentChatEntry& entry) noexcept;
    void FillDetails(const AgentChatEntry& entry) noexcept;

    uint64 entry_;
    Optional<uint32> shown_;
    bool open_ = false;
    bool tellsWhy_ = false;
    bool last_ = false;
    bool rounded_ = false;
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
