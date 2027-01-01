#include "AssistantNoticeCard.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 NoticePadding{14, 12, 14, 12};
constexpr float NoticeGap = 9.0f;
constexpr Vec2 ButtonGap{6, 6};
constexpr float CommandRadius = 6.0f;
constexpr Vec4 CommandPadding{8, 6, 8, 6};

bool IsHarmless(AgentChatFault fault) noexcept {
    return fault == AgentChatFault::Forgot || fault == AgentChatFault::NotChanged ||
           fault == AgentChatFault::PicturesDropped || fault == AgentChatFault::NotOffered ||
           fault == AgentChatFault::Damaged;
}

} // namespace

Result<void> AssistantNoticeCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    parts.Check(SetStyleBrush(
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, AssistantStyle::CardRadius,
                                   ui::ThemeSlot::Dropdown, AssistantStyle::Outline)));
    parts.Check(SetPadding(NoticePadding));
    return parts.Take();
}

Result<void> AssistantNoticeCard::Refresh(const AgentChat& chat) noexcept {
    // 알림은 바뀌지 않는다. 다시 보낼 수 있는지만 바뀐다.
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    if (filled_) {
        ShowRetry();
        ShowLink();
        return view_.parts.Take();
    }

    filled_ = true;
    AssistantParts& parts = view_.parts;
    const bool harmless = IsHarmless(entry->fault);
    auto row = parts.Row(NoticeGap);
    auto column = parts.Column(NoticeGap * 0.5f);
    const Text title = AssistantText::FaultTitle(*entry, view_.agent);
    auto titleText =
        parts.Paragraph(title, AssistantStyle::Strong(), ui::ColorRef{ui::ColorSource::Foreground});
    parts.AddBeside(
        row,
        parts.Icon(harmless ? ui::icons::Info : assistant_icons::Failed, AssistantStyle::IconSize,
                   harmless ? AssistantStyle::Dim() : AssistantStyle::Slot(ui::ThemeSlot::Error)),
        AssistantStyle::IconSize, titleText);
    parts.Add(row, column, ui::Fill(1));
    parts.Add(column, titleText);
    const Text help = AssistantText::FaultHelp(*entry, view_.agent);
    if (!help.IsEmpty()) {
        parts.Add(column, parts.Paragraph(help, AssistantStyle::Body(), AssistantStyle::Dim()));
    }

    if (entry->fault == AgentChatFault::SignIn) {
        StringBuilder<256> command(parts.GetAllocator());
        view_.actions.WriteSignIn(command);
        parts.Check(signIn_.TryAssign(command.View()));
        if (!signIn_.IsEmpty()) {
            parts.Add(column,
                      parts.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, CommandRadius),
                                CommandPadding,
                                parts.Selectable(signIn_.View(), AssistantStyle::Mono(),
                                                 ui::ColorRef{ui::ColorSource::Foreground})));
        }
    }

    if (const StringView said = AssistantSaid::NoticeWords(*entry); !said.IsEmpty()) {
        said_ = parts.Selectable(said, AssistantStyle::Mono(), AssistantStyle::Dim());
        parts.Add(column, said_);
    }

    auto buttons = parts.Make<ui::WrapStack>();
    if (buttons) {
        buttons->SetUseAllottedSize(true);
        parts.Check(buttons->SetSpacing(ButtonGap));
    }

    const auto offer = [&](const Text& name, bool primary, Delegate<void()>&& run) noexcept {
        auto button = parts.TextButton(name, primary, static_cast<Delegate<void()>&&>(run));
        if (button && buttons) {
            parts.Check(buttons->TryAddSlot(button, {}));
        }

        return button;
    };

    const uint64 turn = entry->turn;
    if (!signIn_.IsEmpty()) {
        offer(Loc("EditorAgent.Notice.CopyCommand", "Copy Command"), true,
              Delegate<void()>::CreateLambda(
                  [this]() noexcept { view_.actions.Copy(signIn_.View()); }));
    }

    if (entry->fault == AgentChatFault::NoEditor) {
        reconnectText_ =
            parts.Label(Text(), AssistantStyle::Small(), ui::ColorRef{ui::ColorSource::Foreground});
        reconnect_ = parts.ButtonOf(
            reconnectText_, AssistantStyle::CardButton(true),
            Delegate<void()>::CreateLambda([this]() noexcept { view_.actions.Reconnect(); }));
        if (reconnect_ && buttons) {
            parts.Check(buttons->TryAddSlot(reconnect_, {}));
        }

        ShowLink();
    }

    if (!harmless && view_.actions.HasMessage(turn)) {
        // 강조하는 단추는 하나다. 먼저 할 일이 따로 있으면 그것이다.
        const bool isFirst = signIn_.IsEmpty() && !reconnect_;
        retry_ = offer(Loc("EditorAgent.Notice.Retry", "Try Again"), isFirst,
                       Delegate<void()>::CreateLambda(
                           [this, turn]() noexcept { view_.actions.Retry(turn, false); }));
        ShowRetry();
    }

    if (entry->fault == AgentChatFault::NotStarted) {
        offer(Loc("EditorAgent.Notice.Settings", "Agent Settings"), false,
              Delegate<void()>::CreateLambda([this]() noexcept { view_.actions.OpenSettings(); }));
    }

    if (entry->fault == AgentChatFault::NotStarted || entry->fault == AgentChatFault::Ended ||
        entry->fault == AgentChatFault::NoEditor) {
        offer(Loc("EditorAgent.Notice.Log", "Open Output Log"), false,
              Delegate<void()>::CreateLambda([this]() noexcept { view_.actions.OpenLog(); }));
    }

    if (buttons && buttons->ChildCount() > 0) {
        ui::StackSlot slot;
        slot.before = NoticeGap * 0.5f;
        parts.Add(column, buttons, slot);
    }

    if (parts.IsGood()) {
        parts.Check(TryAddChild(row));
    }

    return parts.Take();
}

Result<void> AssistantNoticeCard::CollectSaid(Array<AssistantSaid::Part>& out) const noexcept {
    return said_ ? out.TryPushBack({.text = said_->GetPlainText(), .shown = said_})
                 : Result<void>::Success();
}

void AssistantNoticeCard::ShowLink() noexcept {
    if (!reconnect_) {
        return;
    }

    const AgentChatEditorLink link = view_.actions.EditorLink();
    const Text name = link == AgentChatEditorLink::Connected
                          ? Text(Loc("EditorAgent.Notice.Connected", "Connected"))
                      : link == AgentChatEditorLink::Connecting
                          ? Text(Loc("EditorAgent.Notice.Connecting", "Connecting…"))
                          : Text(Loc("EditorAgent.Notice.Reconnect", "Reconnect"));
    view_.parts.SetText(reconnectText_, name, AssistantStyle::Small());
    view_.parts.Name(reconnect_, name);
    reconnect_->SetEnabled(link == AgentChatEditorLink::None);
}

void AssistantNoticeCard::ShowRetry() noexcept {
    if (retry_) {
        const bool may = view_.actions.MaySend();
        retry_->SetEnabled(may);
        view_.parts.ToolTip(retry_, may ? Text() : AssistantText::MayNotSend());
    }
}

} // namespace rocks::editor
