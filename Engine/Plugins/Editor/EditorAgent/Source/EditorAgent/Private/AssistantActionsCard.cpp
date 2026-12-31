#include "AssistantActionsCard.h"

#include "AssistantCard.h"
#include "AssistantStyle.h"
#include "AssistantText.h"
#include "AssistantToolRow.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/VerticalStack.h>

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
            view_.actions.SetCardFold(first_, card_->IsOpen() ? AgentChatFold::Closed
                                                              : AgentChatFold::Open);
        })));
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(card_));
    }

    return parts.Take();
}

Result<void> AssistantActionsCard::Refresh(const AgentChat& chat) noexcept {
    const Span<const AgentChatEntry> entries = chat.Entries();
    usize index = 0;
    while (index < entries.Size() && entries[index].number != first_) {
        ++index;
    }

    if (index == entries.Size()) {
        return Result<void>::Success();
    }

    AssistantParts& parts = view_.parts;
    const AgentChatFold fold = entries[index].cardFold;
    usize count = 0;
    usize failed = 0;
    usize order = sizeof(StateOrder) / sizeof(StateOrder[0]) - 1;
    uint64 started = 0;
    uint64 ended = 0;
    const AgentChatTool* only = nullptr;
    for (; index < entries.Size() && entries[index].tool; ++index, ++count) {
        const AgentChatEntry& entry = entries[index];
        const usize mine = OrderOf(entry.tool->state);
        order = mine < order ? mine : order;
        failed += entry.tool->state == AgentChatToolState::Failed ? 1 : 0;
        only = count == 0 ? entry.tool.Get() : nullptr;
        if (entry.tool->started != 0 && (started == 0 || entry.tool->started < started)) {
            started = entry.tool->started;
        }

        ended = entry.tool->ended > ended ? entry.tool->ended : ended;
        if (count == rows_.Size()) {
            auto row = parts.Make<AssistantToolRow>(view_, entry.number);
            if (!row) {
                return parts.Take();
            }

            parts.Check(row->Build());
            parts.Check(rows_.TryPushBack(row));
            parts.Add(card_->Body(), row);
        }

        if (!parts.Check(rows_[count]->Refresh(chat))) {
            return parts.Take();
        }
    }

    for (usize row = 0; row < rows_.Size(); ++row) {
        rows_[row]->SetLast(row + 1 == rows_.Size());
    }

    const AgentChatToolState state = StateOrder[order];
    const bool isBusy =
        state == AgentChatToolState::Waiting || state == AgentChatToolState::Running;
    const bool isOpen = fold == AgentChatFold::Auto ? isBusy : fold == AgentChatFold::Open;
    // 하나뿐인 도구는 접힌 머리에 그 하는 일을 적는다. 펼치지 않아도 알 수 있다.
    const Text title =
        only != nullptr && !isOpen ? AssistantText::ToolTitle(*only)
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
