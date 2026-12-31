#pragma once

#include "AssistantBlock.h"

#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::editor {

// 답의 링크 가운데 레벨의 객체(rocks:12)와 에셋(/Game/…)을 칩 단추로 바꾼다. 나머지 링크는 보통
// 링크로 둔다.
class AssistantLinkDecorator final : public ui::RichTextDecorator {
public:
    explicit AssistantLinkDecorator(AssistantView& view) noexcept : view_(view) {
    }

    bool Supports(const ui::RichTextTagView& tag) const noexcept override;
    Result<ui::RichTextDecoration> Decorate(Allocator& allocator, const ui::RichTextTagView& tag,
                                            const ui::FontStyle& font) noexcept override;

private:
    AssistantView& view_;
};

} // namespace rocks::editor
