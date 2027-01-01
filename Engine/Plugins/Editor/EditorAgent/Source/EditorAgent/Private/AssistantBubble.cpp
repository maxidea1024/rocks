#include "AssistantBubble.h"

#include "AssistantPictureButton.h"
#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 BubblePadding{15, 10, 15, 10};
constexpr float BubbleGap = 8.0f;
constexpr float ToolSize = 24.0f;
constexpr float ToolGap = 2.0f;
constexpr Vec2 PictureSize{260, 180};
constexpr Vec2 AttachmentSpacing{10, 4};

} // namespace

AssistantBubble::AssistantBubble(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry), text_(allocator) {
}

AssistantBubble::~AssistantBubble() noexcept = default;

Result<void> AssistantBubble::Build() noexcept {
    AssistantParts& parts = view_.parts;
    content_ = parts.Column(BubbleGap);
    bubble_ = parts.Box(
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, AssistantStyle::BubbleRadius,
                                   ui::ThemeSlot::DropdownOutline, AssistantStyle::Outline),
        BubblePadding, content_);
    tools_ = parts.Row(ToolGap);
    parts.Add(tools_, parts.IconButton(ui::icons::Edit, AssistantStyle::SmallIconSize, ToolSize,
                                       Loc("EditorAgent.Bubble.Edit", "Edit and send again"),
                                       Delegate<void()>::CreateLambda([this]() noexcept {
                                           view_.actions.EditMessage(entry_);
                                       })));
    parts.Add(tools_, parts.IconButton(ui::icons::Copy, AssistantStyle::SmallIconSize, ToolSize,
                                       Loc("EditorAgent.Bubble.Copy", "Copy"),
                                       Delegate<void()>::CreateLambda([this]() noexcept {
                                           view_.actions.Copy(text_.View());
                                       })));
    if (parts.IsGood()) {
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        // Frame은 자식 하나만 받으므로 Element의 것으로 둘을 넣고 배치는 여기서 한다.
        parts.Check(Element::TryAddChild(tools_));
        parts.Check(Element::TryAddChild(bubble_));
        ShowTools();
    }

    return parts.Take();
}

Result<void> AssistantBubble::Refresh(const AgentChat& chat) noexcept {
    // 보낸 말은 바뀌지 않는다.
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (filled_ || entry == nullptr) {
        return Result<void>::Success();
    }

    filled_ = true;
    AssistantParts& parts = view_.parts;
    if (!entry->attachments.IsEmpty()) {
        // 입력 칸의 칩처럼 옆으로 잇고 모자라면 줄을 바꾼다.
        auto chips = parts.Make<ui::WrapStack>();
        if (!chips) {
            return parts.Take();
        }

        chips->SetUseAllottedSize(true);
        parts.Check(chips->SetSpacing(AttachmentSpacing));
        for (usize index = 0; index < entry->attachments.Size() && parts.IsGood(); ++index) {
            const AgentChatAttachment& attachment = entry->attachments[index];
            Array<uint8> png(parts.GetAllocator());
            if (auto picture = chat.CopyPicture(entry_, index, png)
                                   ? parts.Picture(png.View(), PictureSize)
                                   : SharedPtr<AssistantPictureButton>()) {
                parts.Check(chips->TryAddSlot(picture, {}));
                continue;
            }

            auto row = parts.Row(BubbleGap * 0.5f);
            const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
            parts.Add(row,
                      parts.Icon(AssistantText::AttachmentIcon(attachment.kind),
                                 AssistantStyle::SmallIconSize, AssistantStyle::Dim()),
                      middle);
            auto name = parts.Label(Text::FromValue(attachment.name.View()),
                                    AssistantStyle::Small(), AssistantStyle::Dim());
            // 이름이 길면 말풍선 안에서 줄인다.
            ui::StackSlot wide = ui::Fill(1);
            wide.alignment = ui::StackAlignment::Center;
            parts.Add(row, name, wide);
            if (row) {
                parts.Check(chips->TryAddSlot(row, {.shrinksToLine = true}));
            }
        }

        parts.Add(content_, chips);
    }

    parts.Check(text_.TryAssign(entry->text.View()));
    shown_ = parts.Selectable(text_.View(), AssistantStyle::Body(),
                              AssistantStyle::Slot(ui::ThemeSlot::White));
    parts.Add(content_, shown_);
    return parts.Take();
}

Result<void> AssistantBubble::CollectSaid(Array<AssistantSaid::Part>& out) const noexcept {
    return shown_ ? out.TryPushBack({.text = text_.View(), .shown = shown_})
                  : Result<void>::Success();
}

Vec2 AssistantBubble::ComputeDesiredSize(float) const noexcept {
    if (!bubble_) {
        return {};
    }

    // 줄바꿈 글과 같은 규칙이다: 마지막으로 놓인 폭에서의 높이다.
    return arrangedHeight_ > 0 ? Vec2{0, arrangedHeight_} : bubble_->GetDesiredSize();
}

Vec2 AssistantBubble::BubbleSize(float width) noexcept {
    // 글이 원하는 폭은 앞서 줄을 바꾼 결과라, 창이 넓어지면 다시 재야 말풍선도 넓어진다.
    const float room = math::Max(0.0f, width * AssistantStyle::BubbleShare);
    const Vec2 measured = bubble_->MeasureForWidth(room);
    return {math::Min(math::Ceil(measured.x) + 1, room), measured.y};
}

Vec2 AssistantBubble::MeasureForWidth(float width) noexcept {
    return bubble_ ? Vec2{width, BubbleSize(width).y} : Vec2{};
}

Result<void> AssistantBubble::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!bubble_) {
        return Result<void>::Success();
    }

    const Vec2 size = BubbleSize(geometry.size.x);
    if (size.y != arrangedHeight_) {
        arrangedHeight_ = size.y;
        InvalidateLayout();
    }

    const float left = geometry.size.x - size.x;
    auto arranged =
        bubble_->ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, left, 0}, {}, {}));
    if (!arranged) {
        return arranged;
    }

    const Vec2 tools = tools_->GetDesiredSize();
    return tools_->ArrangeIfNeeded(geometry.MakeChild(
        tools, {1, 0, 0, 1, left - tools.x - BubbleGap, size.y - tools.y}, {}, {}));
}

void AssistantBubble::OnMouseEnter(uint32) noexcept {
    ++hovers_;
    ShowTools();
}

void AssistantBubble::OnMouseLeave(uint32) noexcept {
    hovers_ -= hovers_ > 0 ? 1 : 0;
    ShowTools();
}

void AssistantBubble::OnFocusWithinChanged(uint32, bool within) noexcept {
    focuses_ = within ? focuses_ + 1 : focuses_ - (focuses_ > 0 ? 1 : 0);
    ShowTools();
}

void AssistantBubble::ShowTools() noexcept {
    // 접으면 Tab으로 닿을 수 없으므로 보이지 않게만 한다.
    if (tools_) {
        (void)tools_->SetRenderOpacity(hovers_ + focuses_ > 0 ? 1.0f : 0.0f);
    }
}

} // namespace rocks::editor
