#include "AssistantDecisionRow.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Localization/Loc.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float RowGap = 9.0f;
constexpr float LineGap = 4.0f;
constexpr float QuestionGap = 8.0f;
// 무엇을 물었는지 알아볼 만큼이다. 전부는 물을 때 보였다.
constexpr usize MaxDetailBytes = 600;

} // namespace

Result<void> AssistantDecisionRow::Build() noexcept {
    return SetStyleBrush(ui::StyleBrush::None());
}

Result<void> AssistantDecisionRow::Refresh(const AgentChat& chat) noexcept {
    // 끝난 물음은 바뀌지 않는다.
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (filled_ || entry == nullptr || !entry->decision) {
        return Result<void>::Success();
    }

    filled_ = true;
    AssistantParts& parts = view_.parts;
    const AgentChatDecision& decision = *entry->decision;
    const AssistantText::Mark mark = AssistantText::DecisionMark(decision.outcome);
    const Text said = AssistantText::Decision(decision);
    const ui::ColorRef bright{ui::ColorSource::Foreground};
    auto row = parts.Row(RowGap);
    auto column = parts.Column(LineGap);
    parts.Add(row, parts.Icon(mark.icon, AssistantStyle::IconSize, mark.color),
              {.alignment = ui::StackAlignment::Start});
    parts.Add(row, column, ui::Fill(1));
    parts.Add(column, parts.Paragraph(said, AssistantStyle::Body(), AssistantStyle::Dim()));
    if (decision.questions.IsEmpty() && decision.kind != AgentChatRequestKind::Plan) {
        const StringView what =
            decision.detail.IsEmpty() ? decision.title.View() : decision.detail.View();
        const StringView shown = what.TrimAscii().LeftBytesAtCodePoint(MaxDetailBytes);
        if (!shown.IsEmpty()) {
            parts.Add(column, parts.Selectable(shown, AssistantStyle::Mono(), bright));
        }
    }

    for (const AgentChatQuestion& question : decision.questions) {
        auto lines = parts.Column(LineGap);
        parts.Add(lines, parts.Paragraph(Text::FromValue(question.text.View()),
                                         AssistantStyle::Small(), AssistantStyle::Dim()));
        parts.Add(lines, question.answer.IsEmpty()
                             ? parts.Paragraph(Loc("EditorAgent.Decision.NoAnswer", "No answer"),
                                               AssistantStyle::Body(), AssistantStyle::Dim())
                             : parts.Paragraph(Text::FromValue(question.answer.View()),
                                               AssistantStyle::Strong(), bright));
        parts.Add(column, lines, {.before = QuestionGap - LineGap});
    }

    if (!decision.note.IsEmpty()) {
        parts.Add(column, parts.Paragraph(Text::FromValue(decision.note.View()),
                                          AssistantStyle::Body(), bright));
    }

    parts.Name(column, said);
    if (parts.IsGood()) {
        parts.Check(TryAddChild(row));
    }

    return parts.Take();
}

} // namespace rocks::editor
