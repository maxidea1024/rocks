#include "AgentChatMarkdown.h"

namespace rocks::editor {

namespace {

constexpr StringView ToolStateWord(AgentChatToolState state) noexcept {
    switch (state) {
    case AgentChatToolState::Failed:
        return " (failed)";
    case AgentChatToolState::Declined:
        return " (declined)";
    case AgentChatToolState::Cancelled:
        return " (stopped)";
    case AgentChatToolState::Waiting:
    case AgentChatToolState::Running:
    case AgentChatToolState::Done:
    case AgentChatToolState::Unknown:
        break;
    }

    return {};
}

void WriteTool(const AgentChatTool& tool, StringBuilderBase& out) noexcept {
    out.Append("- `").Append(tool.name.View()).Append("`");
    const StringView what = tool.title.IsEmpty() ? tool.subject.View() : tool.title.View();
    if (!what.IsEmpty()) {
        out.Append(" ").Append(what);
    }

    out.Append(ToolStateWord(tool.state)).Append("\n");
}

void WriteDecision(const AgentChatDecision& decision, StringBuilderBase& out) noexcept {
    const bool asks = decision.kind == AgentChatRequestKind::Question;
    switch (decision.outcome) {
    case AgentChatOutcome::Allowed:
    case AgentChatOutcome::AllowedInChat:
        out.Append(asks ? "You answered" : "You allowed");
        break;
    case AgentChatOutcome::Declined:
        out.Append(asks ? "You skipped" : "You declined");
        break;
    case AgentChatOutcome::Withdrawn:
        out.Append("Not answered");
        break;
    }

    if (!asks) {
        out.Append(": ").Append(decision.kind == AgentChatRequestKind::Plan
                                    ? StringView("the plan")
                                    : decision.title.View());
    }

    for (const AgentChatQuestion& question : decision.questions) {
        out.Append("\n- ").Append(question.text.View()).Append(" ").Append(question.answer.View());
    }

    if (!decision.note.IsEmpty()) {
        out.Append("\n> ").Append(decision.note.View());
    }
}

void WriteChanges(const AgentChatEntry& entry, StringBuilderBase& out) noexcept {
    usize changes = 0;
    for (const AgentLevelEditRecord& edit : entry.edits) {
        changes += edit.changes.Size() + edit.more;
    }

    if (changes > 0) {
        out.AppendFormat("- Level: {} changes{}\n", changes, entry.reverted ? " (undone)" : "");
    }

    for (const AgentChatFileChange& file : entry.files) {
        out.Append("- File: `").Append(file.path.View()).Append("`\n");
    }
}

} // namespace

void WriteAgentChatAnswer(const AgentChat& chat, uint64 turn, StringBuilderBase& out) noexcept {
    for (const AgentChatEntry& entry : chat.Entries()) {
        if (entry.turn == turn && entry.kind == AgentChatEntryKind::Answer) {
            out.Append(out.IsEmpty() ? "" : "\n\n").Append(entry.text.View().TrimAscii());
        }
    }
}

void WriteAgentChatMarkdown(const AgentChat& chat, StringView agent,
                            StringBuilderBase& out) noexcept {
    out.Append("# ").Append(chat.Title().IsEmpty() ? StringView("Chat") : chat.Title());
    AgentChatEntryKind last = AgentChatEntryKind::User;
    uint64 turn = 0;
    for (const AgentChatEntry& entry : chat.Entries()) {
        const bool user = entry.kind == AgentChatEntryKind::User;
        const bool speakerChanges =
            turn != entry.turn || (last == AgentChatEntryKind::User) != user;
        if (entry.kind == AgentChatEntryKind::Thought) {
            continue;
        }

        const bool lists =
            entry.kind == AgentChatEntryKind::Tool || entry.kind == AgentChatEntryKind::Changes;
        const bool listed = last == AgentChatEntryKind::Tool || last == AgentChatEntryKind::Changes;
        if (speakerChanges) {
            out.Append("\n\n## ").Append(user ? StringView("You") : agent).Append("\n\n");
        } else if (!lists || !listed) {
            out.Append("\n\n");
        }

        turn = entry.turn;
        last = entry.kind;
        switch (entry.kind) {
        case AgentChatEntryKind::Tool:
            if (entry.tool) {
                WriteTool(*entry.tool, out);
            }
            break;
        case AgentChatEntryKind::Changes:
            WriteChanges(entry, out);
            break;
        case AgentChatEntryKind::Plan:
            for (const AgentChatPlanStep& step : entry.steps) {
                out.Append(step.state == AgentChatPlanStepState::Done ? "- [x] " : "- [ ] ")
                    .Append(step.text.View())
                    .Append("\n");
            }
            break;
        case AgentChatEntryKind::User:
            for (const AgentChatAttachment& attachment : entry.attachments) {
                out.Append("> ").Append(attachment.name.View()).Append("\n");
            }

            out.Append(entry.attachments.IsEmpty() ? "" : "\n").Append(entry.text.View());
            break;
        case AgentChatEntryKind::Request:
            if (entry.decision) {
                WriteDecision(*entry.decision, out);
            }
            break;
        case AgentChatEntryKind::Answer:
        case AgentChatEntryKind::Notice:
        case AgentChatEntryKind::Thought:
            out.Append(entry.text.View().TrimAscii());
            break;
        }
    }

    out.Append("\n");
}

} // namespace rocks::editor
