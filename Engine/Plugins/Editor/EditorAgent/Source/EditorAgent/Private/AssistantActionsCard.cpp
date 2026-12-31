#include "AssistantActionsCard.h"

#include "AssistantCard.h"
#include "AssistantStyle.h"
#include "AssistantText.h"
#include "AssistantToolRow.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 여러 도구의 상태를 하나로 말한다. 앞의 것이 이긴다.
constexpr AgentChatToolState StateOrder[] = {
    AgentChatToolState::Waiting,  AgentChatToolState::Running,   AgentChatToolState::Failed,
    AgentChatToolState::Declined, AgentChatToolState::Cancelled, AgentChatToolState::Unknown,
    AgentChatToolState::Done};

usize OrderOf(AgentChatToolState state) noexcept {
    for (usize index = 0; index < sizeof(StateOrder) / sizeof(StateOrder[0]); ++index) {
        if (StateOrder[index] == state) {
            return index;
        }
    }

    return 0;
}

} // namespace

AssistantActionsCard::AssistantActionsCard(Allocator& allocator, AssistantView& view,
                                           uint64 first) noexcept
    : AssistantBlock(allocator, view), first_(first), rows_(allocator) {
}

AssistantActionsCard::~AssistantActionsCard() noexcept = default;

Result<void> AssistantActionsCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    card_ = parts.Make<AssistantCard>(parts);
    if (card_) {
        parts.Check(card_->Build(Delegate<void()>::CreateLambda([this]() noexcept {
            const bool opens = !card_->IsOpen();
            view_.actions.SetCardFold(first_, opens ? AgentChatFold::Open : AgentChatFold::Closed);
            // 하나뿐이면 접힌 머리가 이미 하는 일을 말했다. 바로 자세한 내용을 보인다.
            if (opens && rows_.Size() == 1) {
                view_.actions.SetFold(first_, AgentChatFold::Open);
            }
        })));
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(card_));
        earlier_ = MakeEarlier();
        parts.Add(card_->Body(), earlier_);
    }

    return parts.Take();
}

SharedPtr<ui::Element> AssistantActionsCard::MakeEarlier() noexcept {
    AssistantParts& parts = view_.parts;
    earlierText_ = parts.Label(Text(), AssistantStyle::Body(), AssistantStyle::Dim());
    auto row = parts.Row();
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    parts.Add(row, earlierText_, wide);
    ui::ButtonStyle style = AssistantStyle::PlainButton(0);
    style.hovered = ui::StyleBrush::Color(ui::ThemeSlot::Panel);
    style.pressed = ui::StyleBrush::Color(ui::ThemeSlot::Dropdown);
    auto button = parts.ButtonOf(parts.Sized(0, AssistantStyle::CardRowHeight, row), style,
                                 Delegate<void()>::CreateLambda([this]() noexcept {
                                     showsAll_ = true;
                                     // 펼침과 같은 길로 다시 그리고 보던 자리를 지킨다.
                                     view_.actions.SetCardFold(first_, AgentChatFold::Open);
                                 }));
    if (button) {
        button->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
        parts.Check(button->SetContentPadding(
            {AssistantToolRow::TitleLeft, 0, AssistantStyle::CardPadding, 0}));
    }

    return button;
}

void AssistantActionsCard::DropRowsBefore(uint64 first) noexcept {
    ui::VerticalStack& body = *card_->Body();
    usize gone = 0;
    while (gone < rows_.Size() && rows_[gone]->Entry() != first) {
        ++gone;
    }

    for (; gone > 0; --gone) {
        static_cast<void>(body.RemoveSlot(*rows_[0]));
        static_cast<void>(rows_.TryRemoveAt(0));
    }
}

Result<void> AssistantActionsCard::Refresh(const AgentChat& chat) noexcept {
    const Span<const AgentChatEntry> entries = chat.Entries();
    const AgentChatEntry* const lead = chat.Entry(first_);
    if (lead == nullptr) {
        return Result<void>::Success();
    }

    AssistantParts& parts = view_.parts;
    const usize begin = static_cast<usize>(lead - entries.Data());
    usize failed = 0;
    usize order = sizeof(StateOrder) / sizeof(StateOrder[0]) - 1;
    uint64 started = 0;
    uint64 ended = 0;
    usize end = begin;
    for (; end < entries.Size() && entries[end].tool; ++end) {
        const AgentChatTool& tool = *entries[end].tool;
        const usize mine = OrderOf(tool.state);
        order = mine < order ? mine : order;
        failed += tool.state == AgentChatToolState::Failed ? 1 : 0;
        if (tool.started != 0 && (started == 0 || tool.started < started)) {
            started = tool.started;
        }

        ended = tool.ended > ended ? tool.ended : ended;
    }

    const usize count = end - begin;
    const usize hidden = showsAll_ || count <= MaxRows ? 0 : count - MaxRows;
    if (count > 0) {
        DropRowsBefore(entries[begin + hidden].number);
    }

    for (usize index = 0; index < count - hidden; ++index) {
        if (index == rows_.Size()) {
            auto row = parts.Make<AssistantToolRow>(view_, entries[begin + hidden + index].number);
            if (!row) {
                return parts.Take();
            }

            parts.Check(row->Build());
            parts.Check(rows_.TryPushBack(row));
            parts.Add(card_->Body(), row);
        }

        if (!parts.Check(rows_[index]->Refresh(chat))) {
            return parts.Take();
        }
    }

    for (usize row = 0; row < rows_.Size(); ++row) {
        rows_[row]->SetLast(row + 1 == rows_.Size());
    }

    earlier_->SetVisibility(hidden > 0 ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (hidden > 0) {
        const Text more = Text::Format(
            Loc("EditorAgent.Actions.Earlier",
                "Show {Count, plural, one {# earlier action} other {# earlier actions}}"),
            {{"Count", hidden}});
        parts.SetText(earlierText_, more, AssistantStyle::Body());
        parts.Name(earlier_, more);
    }

    // 도구 하나가 끝나고 다음 것이 오기 전에도 일하는 중이다. 그 틈에 접히면 화면이 뛴다.
    bool isLast = chat.IsWorking();
    for (usize index = end; isLast && index < entries.Size(); ++index) {
        isLast = entries[index].kind == AgentChatEntryKind::Answer &&
                 entries[index].text.View().TrimAscii().IsEmpty();
    }

    AgentChatToolState state = StateOrder[order];
    const bool isBusy =
        isLast || state == AgentChatToolState::Waiting || state == AgentChatToolState::Running;
    state = isBusy && state != AgentChatToolState::Waiting ? AgentChatToolState::Running : state;
    const AgentChatFold fold = lead->cardFold;
    const bool isOpen = fold == AgentChatFold::Auto ? isBusy : fold == AgentChatFold::Open;
    // 하나뿐인 도구는 접힌 머리에 그 하는 일을 적는다. 펼치지 않아도 알 수 있다.
    const Text title =
        count == 1 && !isOpen ? AssistantText::ToolTitle(*lead->tool)
        : failed > 0
            ? Text::Format(Loc("EditorAgent.Actions.TitleFailed",
                               "{Count, plural, one {# action} other {# actions}}, {Failed} "
                               "failed"),
                           {{"Count", count}, {"Failed", failed}})
            : Text::Format(Loc("EditorAgent.Actions.Title",
                               "{Count, plural, one {# action} other {# actions}}"),
                           {{"Count", count}});
    const AssistantText::Mark mark = AssistantText::ToolMark(state);
    card_->SetHead(mark.icon, mark.color, title,
                   isBusy ? Text() : AssistantText::Duration(started, ended));
    card_->SetOpen(isOpen);
    return parts.Take();
}

} // namespace rocks::editor
