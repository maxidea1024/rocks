#include "AssistantTurnTools.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ToolSize = 24.0f;
constexpr float ToolGap = 4.0f;
// 첫 단추의 끝에서 아이콘의 그림까지다.
constexpr float IconInset = 6.0f;

bool HasAnswer(const AgentChat& chat, uint64 turn) noexcept {
    for (const AgentChatEntry& entry : chat.Entries()) {
        if (entry.turn == turn && entry.kind == AgentChatEntryKind::Answer) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> AssistantTurnTools::Build() noexcept {
    return SetStyleBrush(ui::StyleBrush::None());
}

Result<void> AssistantTurnTools::Refresh(const AgentChat& chat) noexcept {
    const AgentChatTurn* const turn = chat.Turn(turn_);
    if (turn == nullptr || turn->IsOpen()) {
        return Result<void>::Success();
    }

    if (filled_) {
        ShowRetry();
        return view_.parts.Take();
    }

    filled_ = true;
    AssistantParts& parts = view_.parts;
    auto row = parts.Row(ToolGap);
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    if (HasAnswer(chat, turn_)) {
        parts.Add(row,
                  parts.IconButton(ui::icons::Copy, AssistantStyle::SmallIconSize, ToolSize,
                                   Loc("EditorAgent.Turn.Copy", "Copy answer"),
                                   Delegate<void()>::CreateLambda(
                                       [this]() noexcept { view_.actions.CopyAnswer(turn_); })),
                  middle);
    }

    if (view_.actions.HasMessage(turn_)) {
        auto menu = parts.MenuButton(
            parts.Icon(assistant_icons::Retry, AssistantStyle::SmallIconSize,
                       ui::ColorRef{ui::ColorSource::Foreground}),
            AssistantStyle::PlainButton(AssistantStyle::ChipRadius), ui::MenuPlacement::Above,
            /*checksAtEnd*/ false,
            ui::MenuFill::CreateLambda([this](ui::MenuBuilder& items) noexcept {
                // 앞 차례의 변경 위에 같은 일을 또 하지 않게 되돌리고 보내는 것을 먼저 권한다.
                if (view_.actions.HasUndoableChanges(turn_)) {
                    items.AddEntry(Loc("EditorAgent.Turn.UndoAndRetry", "Undo Changes and Send"),
                                   {.execute = Delegate<void()>::CreateLambda(
                                        [this]() noexcept { view_.actions.Retry(turn_, true); }),
                                    .icon = assistant_icons::Changes});
                }

                items.AddEntry(Loc("EditorAgent.Turn.RetryOnly", "Send Again"),
                               {.execute = Delegate<void()>::CreateLambda(
                                    [this]() noexcept { view_.actions.Retry(turn_, false); }),
                                .icon = assistant_icons::Retry});
                return Result<void>::Success();
            }));
        if (menu) {
            menu->SetDesiredSize({ToolSize, ToolSize});
        }

        parts.Name(menu, Loc("EditorAgent.Turn.Retry", "Send again"));
        parts.Add(row, menu, middle);
        retry_ = menu;
        ShowRetry();
    }

    // 누르는 것이 없는 시계다. 올리면 자세한 것이 보인다.
    auto clock =
        parts.Pad({0, 0, 0, 0}, parts.Icon(assistant_icons::Clock, AssistantStyle::SmallIconSize,
                                           ui::ColorRef{ui::ColorSource::Foreground}));
    if (clock) {
        clock->SetDesiredSize({ToolSize, ToolSize});
        clock->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    }

    const Text details = AssistantText::TurnDetails(*turn);
    parts.ToolTip(clock, details);
    parts.Name(clock, details);
    parts.Add(row, clock, middle);
    const Text state =
        turn->state == AgentChatTurnState::Stopped
            ? Text(Loc("EditorAgent.Turn.Stopped", "Stopped"))
        : turn->state == AgentChatTurnState::Interrupted
            ? Text(Loc("EditorAgent.Turn.Interrupted", "The editor closed before this ended"))
            : Text();
    if (!state.IsEmpty()) {
        parts.Add(row, parts.Label(state, AssistantStyle::Small(), AssistantStyle::Dim()), middle);
    }

    if (parts.IsGood()) {
        parts.Check(TryAddChild(row));
    }

    return parts.Take();
}

float AssistantTurnTools::Outdent() const noexcept {
    return IconInset;
}

void AssistantTurnTools::ShowRetry() noexcept {
    if (retry_) {
        const bool may = view_.actions.MaySend();
        retry_->SetEnabled(may);
        view_.parts.ToolTip(retry_, may ? Loc("EditorAgent.Turn.Retry", "Send again")
                                        : AssistantText::MayNotSend());
    }
}

} // namespace rocks::editor
