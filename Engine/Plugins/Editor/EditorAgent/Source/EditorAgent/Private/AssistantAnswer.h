#pragma once

#include "AssistantBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class MarkdownView;

} // namespace rocks::ui

namespace rocks::editor {

class AssistantLinkDecorator;

// 에이전트의 답이다. 바탕 없는 마크다운이고, 흘러오는 동안 끝난 문단은 다시 만들지 않는다.
// 객체와 에셋을 가리키는 링크는 칩으로 보인다(AssistantLinkDecorator).
class AssistantAnswer final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantAnswer, AssistantBlock)

public:
    AssistantAnswer(Allocator& allocator, AssistantView& view, uint64 entry) noexcept;
    ~AssistantAnswer() noexcept override;

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;
    Result<void> CollectSaid(Array<AssistantSaid::Part>& out) const noexcept override;

private:
    uint64 entry_;
    // 화면에 있는 글의 revision이다.
    Optional<uint32> shown_;
    SharedPtr<ui::MarkdownView> markdown_;
    SharedPtr<AssistantLinkDecorator> links_;
};

// parts의 글꼴과 모양으로 마크다운을 만든다. 링크는 actions가 열고, 객체와 에셋의 링크는 links가
// 칩으로 만든다. 표가 둘 넘게 가리키면 표 아래에 모두 고르는 단추가 있다.
SharedPtr<ui::MarkdownView>
MakeAssistantMarkdown(AssistantView& view, const SharedPtr<AssistantLinkDecorator>& links) noexcept;

} // namespace rocks::editor
