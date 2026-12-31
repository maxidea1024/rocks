#include "AssistantMentionList.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Core/Move.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ListEdge = AssistantMentionList::Padding * 0.5f;
constexpr Vec4 ListPadding{ListEdge, ListEdge, ListEdge, ListEdge};
constexpr float RowRadius = 6.0f;
constexpr float RowGap = 8.0f;
constexpr Vec4 RowPadding{8, 0, 8, 0};

ui::ButtonStyle RowStyle(bool chosen) noexcept {
    ui::ButtonStyle style = AssistantStyle::PlainButton(RowRadius);
    style.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, RowRadius);
    if (chosen) {
        style.normal = style.hovered;
        style.normalForeground = AssistantStyle::Slot(ui::ThemeSlot::White);
    }

    return style;
}

} // namespace

AssistantMentionList::AssistantMentionList(Allocator& allocator, AssistantParts& parts,
                                           Pick&& onPicked) noexcept
    : Frame(allocator), parts_(parts), onPicked_(rocks::Move(onPicked)), rows_(allocator) {
}

AssistantMentionList::~AssistantMentionList() noexcept = default;

Result<void> AssistantMentionList::Build() noexcept {
    list_ = parts_.Column();
    if (parts_.IsGood()) {
        ui::StyleBrush box =
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, AssistantStyle::CardRadius,
                                       ui::ThemeSlot::DropdownOutline, AssistantStyle::Outline);
        parts_.Check(SetStyleBrush(box));
        parts_.Check(SetPadding(ListPadding));
        parts_.Check(TryAddChild(list_));
        SetVisibility(ui::Visibility::Collapsed);
    }

    return parts_.Take();
}

Result<void> AssistantMentionList::Show(Span<const AssistantMention> mentions) noexcept {
    if (mentions.IsEmpty() && rows_.IsEmpty()) {
        return Result<void>::Success();
    }

    rows_.Clear();
    while (list_->ChildCount() > 0) {
        list_->RemoveSlot(*list_->ChildAt(list_->ChildCount() - 1));
    }

    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    for (usize index = 0; index < mentions.Size() && index < MaxShown; ++index) {
        const AssistantMention& mention = mentions[index];
        const Text name = Text::FromValue(mention.name.View());
        auto row = parts_.Row(RowGap);
        parts_.Add(row,
                   parts_.Icon(AssistantText::AttachmentIcon(mention.kind),
                               AssistantStyle::SmallIconSize, AssistantStyle::Dim()),
                   middle);
        parts_.Add(
            row,
            parts_.Label(name, AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground}),
            wide);
        parts_.Add(row,
                   parts_.Label(Text::FromValue(mention.note.View()), AssistantStyle::Small(),
                                AssistantStyle::Dim()),
                   middle);
        auto button = parts_.ButtonOf(parts_.Sized(0, RowHeight, row), RowStyle(index == 0),
                                      Delegate<void()>::CreateLambda([this, index]() noexcept {
                                          onPicked_.ExecuteIfBound(index);
                                      }));
        if (!button) {
            break;
        }

        // 누르는 동안에도 입력 칸이 초점을 가진다.
        button->SetFocusable(false);
        button->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
        parts_.Check(button->SetContentPadding(RowPadding));
        parts_.Name(button, name);
        parts_.Add(list_, button);
        parts_.Check(rows_.TryPushBack(rocks::Move(button)));
    }

    chosen_ = 0;
    ShowRows();
    return parts_.Take();
}

void AssistantMentionList::SetRoom(usize rows) noexcept {
    if (room_ == rows) {
        return;
    }

    room_ = rows;
    ShowRows();
    if (chosen_ != 0 && chosen_ >= ShownRows()) {
        Choose(0);
    }
}

void AssistantMentionList::ShowRows() noexcept {
    const usize shown = ShownRows();
    for (usize index = 0; index < rows_.Size(); ++index) {
        rows_[index]->SetVisibility(index < shown ? ui::Visibility::Visible
                                                  : ui::Visibility::Collapsed);
    }

    SetVisibility(shown == 0 ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

void AssistantMentionList::Choose(usize index) noexcept {
    parts_.Check(rows_[chosen_]->SetStyle(RowStyle(false)));
    parts_.Check(rows_[chosen_]->SetContentPadding(RowPadding));
    chosen_ = index;
    parts_.Check(rows_[chosen_]->SetStyle(RowStyle(true)));
    parts_.Check(rows_[chosen_]->SetContentPadding(RowPadding));
}

void AssistantMentionList::Move(int32 step) noexcept {
    if (const usize count = ShownRows(); count > 0) {
        Choose((chosen_ + count + static_cast<usize>(static_cast<int64>(count) + step)) % count);
    }
}

} // namespace rocks::editor
