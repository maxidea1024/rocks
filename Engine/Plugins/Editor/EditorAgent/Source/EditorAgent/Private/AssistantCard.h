#pragma once

#include "AssistantBlock.h"
#include "AssistantParts.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class Button;
class HorizontalStack;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

// 머리를 누르면 펼치고 접는 둥근 카드다. 펼침은 부른 쪽이 정한다(SetOpen).
//
//   ┌ ✓ 제목 ············ 덧글 ˄ ┐
//   │ 몸                          │
//   │ 발(접어도 보인다)           │
//   └─────────────────────────────┘
class AssistantCard final : public ui::Frame {
    ROCKS_UI_ELEMENT(AssistantCard, Frame)

public:
    AssistantCard(Allocator& allocator, AssistantParts& parts) noexcept;
    ~AssistantCard() noexcept override;

    Result<void> Build(Delegate<void()>&& onToggled) noexcept;
    // icon이 비면 도는 표시다. detail은 오른쪽에 흐리게 보이고 비어도 된다.
    void SetHead(ui::VectorImageKey icon, ui::ColorRef iconColor, const Text& title,
                 const Text& detail) noexcept;
    void SetOpen(bool open) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // 제목과 덧글 사이에 두는 것이다. 접혀 있으므로 채운 뒤 보이게 한다.
    const SharedPtr<ui::HorizontalStack>& HeadEnd() const noexcept {
        return end_;
    }

    const SharedPtr<ui::VerticalStack>& Body() const noexcept {
        return body_;
    }

    const SharedPtr<ui::VerticalStack>& Foot() const noexcept {
        return foot_;
    }

private:
    AssistantParts& parts_;
    SharedPtr<ui::Button> head_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::Element> spinner_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::HorizontalStack> end_;
    SharedPtr<ui::TextLabel> detail_;
    SharedPtr<ui::Frame> chevron_;
    SharedPtr<ui::VerticalStack> body_;
    SharedPtr<ui::VerticalStack> foot_;
    bool open_ = false;
};

} // namespace rocks::editor
