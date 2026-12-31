#pragma once

#include "AssistantBlock.h"

#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::editor {

// 답 안에서 객체나 에셋을 가리키는 작은 단추다. 누르면 에디터에서 보인다.
class AssistantLinkChip final : public ui::Button {
    ROCKS_UI_ELEMENT(AssistantLinkChip, Button)

public:
    AssistantLinkChip(Allocator& allocator, AssistantView& view) noexcept
        : Button(allocator), view_(view), href_(allocator) {
    }

    // rocks:<번호>이거나 /로 시작하는 에셋 경로다.
    static bool IsEditorLink(StringView href) noexcept;
    static bool IsObjectLink(StringView href) noexcept;
    // rocks:<번호>의 번호다. 아니면 0이다.
    static uint32 ObjectId(StringView href) noexcept;

    Result<void> Build(StringView href, StringView name) noexcept;
    // 가리키는 것이 없어졌으면 흐리게 보이고 툴팁으로 말한다. 다시 생기면 되돌린다.
    Result<void> Refresh() noexcept;

private:
    Result<void> ShowToolTip() noexcept;

    AssistantView& view_;
    String href_;
    bool exists_ = true;
};

} // namespace rocks::editor
