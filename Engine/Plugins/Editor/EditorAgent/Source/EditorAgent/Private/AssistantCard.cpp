#include "AssistantCard.h"

#include "AssistantStyle.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 HeadPadding{AssistantStyle::CardPadding, 0, AssistantStyle::CardPadding, 0};
constexpr float HeadGap = 9.0f;
constexpr float InnerRadius = AssistantStyle::CardInnerRadius;
// 덧글의 끝과 꺽쇠의 그림 사이다. 꺽쇠의 그림은 제 칸보다 좁다.
constexpr float ChevronGap = 4.0f;

// 머리의 바탕이다. 마우스를 올린 바탕은 체크가 묻히지 않게 조금만 밝다. 펼치면 아래 모서리가 몸과
// 맞닿는다.
ui::ButtonStyle HeadStyle(bool open) noexcept {
    const ui::ThemeSlot fill = open ? ui::ThemeSlot::Dropdown : ui::ThemeSlot::Panel;
    ui::ButtonStyle style = AssistantStyle::FilledButton(
        fill, open ? ui::ThemeSlot::DropdownOutline : ui::ThemeSlot::Dropdown, InnerRadius);
    style.normalForeground = AssistantStyle::Slot(ui::ThemeSlot::Foreground);
    if (open) {
        const Vec4 top{InnerRadius, InnerRadius, 0, 0};
        style.normal.cornerRadii = top;
        style.hovered.cornerRadii = top;
        style.pressed.cornerRadii = top;
        style.disabled.cornerRadii = top;
    }

    return style;
}

} // namespace

AssistantCard::AssistantCard(Allocator& allocator, AssistantParts& parts) noexcept
    : Frame(allocator), parts_(parts) {
}

AssistantCard::~AssistantCard() noexcept = default;

Result<void> AssistantCard::Build(Delegate<void()>&& onToggled) noexcept {
    auto stack = parts_.Column();
    auto row = parts_.Row(HeadGap);
    icon_ = parts_.Icon(assistant_icons::Done, AssistantStyle::IconSize, AssistantStyle::Dim());
    spinner_ = parts_.Spinner(AssistantStyle::IconSize);
    title_ =
        parts_.Label(Text(), AssistantStyle::Strong(), ui::ColorRef{ui::ColorSource::Foreground});
    end_ = parts_.Row(HeadGap);
    detail_ = parts_.Label(Text(), AssistantStyle::Body(), AssistantStyle::Dim());
    chevron_ =
        parts_.Icon(ui::icons::ChevronDown, AssistantStyle::ChevronSize, AssistantStyle::Bright());
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    parts_.Add(row, icon_, middle);
    parts_.Add(row, spinner_, middle);
    parts_.Add(row, title_, wide);
    parts_.Add(row, end_, middle);
    parts_.Add(row, detail_, middle);
    parts_.Add(row, chevron_, {.before = ChevronGap, .alignment = ui::StackAlignment::Center});
    head_ = parts_.ButtonOf(parts_.Sized(0, AssistantStyle::CardHeadHeight, row), HeadStyle(false),
                            Move(onToggled));
    body_ = parts_.Column();
    foot_ = parts_.Column();
    parts_.Add(stack, head_);
    parts_.Add(stack, body_);
    parts_.Add(stack, foot_);
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    head_->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    parts_.Check(head_->SetContentPadding(HeadPadding));
    body_->SetVisibility(ui::Visibility::Collapsed);
    end_->SetVisibility(ui::Visibility::Collapsed);
    parts_.Check(SetStyleBrush(
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, AssistantStyle::CardRadius,
                                   ui::ThemeSlot::Dropdown, AssistantStyle::Outline)));
    constexpr float Edge = AssistantStyle::Outline;
    parts_.Check(SetPadding({Edge, Edge, Edge, Edge}));
    parts_.Check(TryAddChild(stack));
    return parts_.Take();
}

void AssistantCard::SetHead(ui::VectorImageKey icon, ui::ColorRef iconColor, const Text& title,
                            const Text& detail) noexcept {
    const bool spins = icon == ui::VectorImageKey{};
    icon_->SetVisibility(spins ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    spinner_->SetVisibility(spins ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    if (!spins) {
        parts_.SetIcon(icon_, icon, AssistantStyle::IconSize, iconColor);
    }

    parts_.SetText(title_, title, AssistantStyle::Strong());
    parts_.SetText(detail_, detail, AssistantStyle::Body());
    detail_->SetVisibility(detail.IsEmpty() ? ui::Visibility::Collapsed
                                            : ui::Visibility::HitTestInvisible);
    parts_.Name(head_, title);
}

void AssistantCard::SetOpen(bool open) noexcept {
    if (open_ == open) {
        return;
    }

    open_ = open;
    body_->SetVisibility(open ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    parts_.SetIcon(chevron_, open ? ui::icons::ChevronUp : ui::icons::ChevronDown,
                   AssistantStyle::ChevronSize, AssistantStyle::Bright());
    parts_.Check(head_->SetStyle(HeadStyle(open)));
}

} // namespace rocks::editor
