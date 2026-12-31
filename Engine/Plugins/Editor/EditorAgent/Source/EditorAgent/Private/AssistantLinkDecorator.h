#pragma once

#include "AssistantBlock.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::editor {

class AssistantLinkChip;

// 답의 링크 가운데 레벨의 객체(rocks:12)와 에셋(/Game/…)을 칩 단추로 바꾼다. 나머지 링크는 보통
// 링크로 둔다.
class AssistantLinkDecorator final : public ui::RichTextDecorator {
public:
    AssistantLinkDecorator(Allocator& allocator, AssistantView& view) noexcept
        : view_(view), chips_(allocator) {
    }

    bool Supports(const ui::RichTextTagView& tag) const noexcept override;
    Result<ui::RichTextDecoration> Decorate(Allocator& allocator, const ui::RichTextTagView& tag,
                                            const ui::FontStyle& font) noexcept override;
    // 만든 칩들이 가리키는 것이 지금도 있는지 다시 본다.
    Result<void> Refresh() noexcept;

private:
    AssistantView& view_;
    Array<WeakPtr<AssistantLinkChip>> chips_;
};

} // namespace rocks::editor
