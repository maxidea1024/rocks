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
constexpr usize MaxReasonBytes = usize{4} << 10;

bool IsHarmless(AgentChatFault fault) noexcept {
    return fault == AgentChatFault::Forgot || fault == AgentChatFault::NotChanged;
}

} // namespace

Result<void> AssistantNoticeCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    parts.Check(SetStyleBrush(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed,
                                                         AssistantStyle::CardRadius,
                                                         ui::ThemeSlot::Dropdown,
                                                         AssistantStyle::Outline)));
    parts.Check(SetPadding(NoticePadding));
    return parts.Take();
}

Result<void> AssistantNoticeCard::Refresh(const AgentChat& chat) noexcept {
    // 알림은 바뀌지 않는다.
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (filled_ || entry == nullptr) {
        return Result<void>::Success();
    }

    filled_ = true;
    AssistantParts& parts = view_.parts;
    const bool harmless = IsHarmless(entry->fault);
    auto row = parts.Row(NoticeGap);
    auto column = parts.Column(NoticeGap * 0.5f);
    parts.Add(row,
              parts.Icon(harmless ? ui::icons::Info : assistant_icons::Failed,
                         AssistantStyle::IconSize,
                         harmless ? AssistantStyle::Dim()
                                  : AssistantStyle::Slot(ui::ThemeSlot::Error)),
              {.alignment = ui::StackAlignment::Start});
    parts.Add(row, column, ui::Fill(1));

    const Text title = AssistantText::FaultTitle(*entry, view_.agent);
    parts.Add(column, parts.Paragraph(title, AssistantStyle::Strong(),
                                      ui::ColorRef{ui::ColorSource::Foreground}));
    const Text help = AssistantText::FaultHelp(*entry, view_.agent);
    if (!help.IsEmpty()) {
        parts.Add(column, parts.Paragraph(help, AssistantStyle::Body(), AssistantStyle::Dim()));
    }

    const StringView said = entry->text.View().TrimAscii();
    if (!said.IsEmpty()) {
        parts.Add(column, parts.Selectable(said.LeftBytesAtCodePoint(MaxReasonBytes),
                                           AssistantStyle::Mono(), AssistantStyle::Dim()));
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
    };

    const uint64 turn = entry->turn;
    const bool canRetry = !harmless && view_.actions.CanRetry(turn);
    if (canRetry) {
        offer(Loc("EditorAgent.Notice.Retry", "Try Again"), true,
              Delegate<void()>::CreateLambda(
                  [this, turn]() noexcept { view_.actions.Retry(turn, false); }));
    }

    if (entry->fault == AgentChatFault::NoEditor) {
        offer(Loc("EditorAgent.Notice.Reconnect", "Reconnect"), true,
              Delegate<void()>::CreateLambda([this]() noexcept { view_.actions.Reconnect(); }));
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

} // namespace rocks::editor
