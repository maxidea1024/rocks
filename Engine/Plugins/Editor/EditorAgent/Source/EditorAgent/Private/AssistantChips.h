#pragma once

#include "AgentChatAttachment.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class WrapStack;

} // namespace rocks::ui

namespace rocks::editor {

// 말에 붙은 것들이다. 폭이 모자라면 줄을 바꾼다. 비면 자리를 차지하지 않는다.
class AssistantChips final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantChips, Frame)

public:
    using Remove = Delegate<void(usize)>;

    // onRemove가 있으면 칩마다 ×가 있다. 인자는 보인 순서다.
    AssistantChips(Allocator& allocator, AssistantParts& parts, Remove&& onRemove) noexcept;
    ~AssistantChips() noexcept override;

    Result<void> Build() noexcept;
    // 같은 것이면 아무 일도 없다.
    Result<void> Show(Span<const AgentChatAttachment> attachments) noexcept;

private:
    bool IsShown(Span<const AgentChatAttachment> attachments) const noexcept;
    SharedPtr<ui::Element> MakeChip(const AgentChatAttachment& attachment, usize index) noexcept;

    AssistantParts& parts_;
    Remove onRemove_;
    SharedPtr<ui::WrapStack> list_;
    Array<String> names_;
    // 그림의 크기다. 이름이 같은 그림을 가린다.
    Array<usize> pictures_;
};

} // namespace rocks::editor
