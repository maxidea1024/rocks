#include "AssistantWaitingList.h"

#include "AssistantStyle.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 BoxPadding{14, 8, 8, 8};
constexpr float RowGap = 7.0f;
constexpr float LineGap = 2.0f;
constexpr float RowHeight = 24.0f;
// 이만큼 보이고 나머지는 안에서 스크롤한다.
constexpr float MaxRows = 3.0f;
constexpr float ToolSize = 22.0f;
constexpr float ToolIcon = 14.0f;
constexpr usize MaxShownBytes = 200;

// 한 줄로 보인다.
StringView FirstLine(StringView text) noexcept {
    text = text.TrimAscii();
    const usize end = text.Find("\n");
    return (end == StringView::NotFound ? text : text.SliceBytes(0, end))
        .LeftBytesAtCodePoint(MaxShownBytes);
}

} // namespace

AssistantWaitingList::AssistantWaitingList(Allocator& allocator, AssistantParts& parts,
                                           AssistantComposerActions& actions) noexcept
    : Frame(allocator), parts_(parts), actions_(actions), shown_(allocator) {
}

AssistantWaitingList::~AssistantWaitingList() noexcept = default;

Result<void> AssistantWaitingList::Build() noexcept {
    auto column = parts_.Column(LineGap);
    auto head = parts_.Row(RowGap);
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    title_ = parts_.Label(Text(), AssistantStyle::Small(), AssistantStyle::Dim());
    send_ = parts_.TextButton(
        Loc("EditorAgent.Waiting.Send", "Send now"), false,
        Delegate<void()>::CreateLambda([this]() noexcept { actions_.SendWaiting(); }));
    parts_.Add(head, title_, wide);
    parts_.Add(head, send_);
    list_ = parts_.Column(LineGap);
    parts_.Add(column, head);
    scroll_ = parts_.Make<ui::ScrollView>();
    if (scroll_) {
        parts_.Check(scroll_->TryAddChild(list_));
        parts_.Add(column, scroll_, {.maxSize = MaxRows * (RowHeight + LineGap) - LineGap});
    }

    if (parts_.IsGood()) {
        parts_.Check(SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, AssistantStyle::CardRadius,
                                       ui::ThemeSlot::Dropdown, AssistantStyle::Outline)));
        parts_.Check(SetPadding(BoxPadding));
        parts_.Check(TryAddChild(column));
        SetVisibility(ui::Visibility::Collapsed);
    }

    return parts_.Take();
}

SharedPtr<ui::Element> AssistantWaitingList::MakeRow(const AgentChatWaiting& waiting) noexcept {
    const uint64 number = waiting.number;
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    auto row = parts_.Row(RowGap);
    const StringView line = FirstLine(waiting.text.View());
    parts_.Add(row,
               parts_.Label(line.IsEmpty() ? Text(Loc("EditorAgent.Waiting.OnlyAttachments",
                                                      "(attachments only)"))
                                           : Text::FromValue(line),
                            AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground}),
               wide);
    parts_.Add(row,
               parts_.IconButton(ui::icons::Edit, ToolIcon, ToolSize,
                                 Loc("EditorAgent.Waiting.Edit", "Edit this message"),
                                 Delegate<void()>::CreateLambda(
                                     [this, number]() noexcept { actions_.EditWaiting(number); })),
               middle);
    parts_.Add(row,
               parts_.IconButton(assistant_icons::Remove, ToolIcon, ToolSize,
                                 Loc("EditorAgent.Waiting.Remove", "Remove this message"),
                                 Delegate<void()>::CreateLambda([this, number]() noexcept {
                                     actions_.RemoveWaiting(number);
                                 })),
               middle);
    return parts_.Sized(0, RowHeight, row);
}

Result<void> AssistantWaitingList::Refresh(const AgentChat* chat, bool held) noexcept {
    // 이 대화는 쉬는데도 기다리면 다른 대화들이 자리를 다 쓰는
    // 것이다(AgentChatLibrary::MaxWorking).
    const bool behindOthers = chat != nullptr && !held && !chat->IsWorking();
    const Span<const AgentChatWaiting> waiting =
        chat != nullptr ? chat->Waiting() : Span<const AgentChatWaiting>();
    bool same =
        drawn_ && held == held_ && behindOthers == behindOthers_ && waiting.Size() == shown_.Size();
    for (usize index = 0; same && index < waiting.Size(); ++index) {
        same = waiting[index].number == shown_[index];
    }

    if (same) {
        return Result<void>::Success();
    }

    const bool isNew = waiting.Size() > shown_.Size();
    drawn_ = true;
    held_ = held;
    behindOthers_ = behindOthers;
    shown_.Clear();
    while (list_->ChildCount() > 0) {
        list_->RemoveSlot(*list_->ChildAt(list_->ChildCount() - 1));
    }

    for (const AgentChatWaiting& message : waiting) {
        parts_.Check(shown_.TryPushBack(message.number));
        parts_.Add(list_, MakeRow(message));
    }

    // 방금 적은 말이 보이게 한다.
    if (isNew) {
        scroll_->ScrollToEnd();
    }

    parts_.SetText(
        title_,
        held           ? Text(Loc("EditorAgent.Waiting.Held", "Not sent because the agent stopped"))
        : behindOthers ? Text(Loc("EditorAgent.Waiting.Others", "Sent when another chat is done"))
                       : Text(Loc("EditorAgent.Waiting.Next", "Sent when the agent is done")),
        AssistantStyle::Small());
    send_->SetVisibility(held ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    SetVisibility(waiting.IsEmpty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    return parts_.Take();
}

} // namespace rocks::editor
