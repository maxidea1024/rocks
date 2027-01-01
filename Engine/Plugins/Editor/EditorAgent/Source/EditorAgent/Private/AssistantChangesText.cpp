#include "AssistantChangesText.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

void Join(Text& joined, Text&& next) noexcept {
    joined = joined.IsEmpty() ? Move(next)
                              : Text::Format(Loc("EditorAgent.Changes.Join", "{First}, {Next}"),
                                             {{"First", joined}, {"Next", next}});
}

} // namespace

Text ChangesTitle(const AgentChangeSummary& summary, usize files) noexcept {
    Text title;
    if (const usize actors = summary.Groups().Size(); actors > 0) {
        Join(title, Text::Format(Loc("EditorAgent.Changes.Actors",
                                     "{Count, plural, one {# actor} other {# actors}}"),
                                 {{"Count", actors}}));
    }

    if (const usize fields = summary.FieldCount(); fields > 0) {
        Join(title, Text::Format(Loc("EditorAgent.Changes.Fields",
                                     "{Count, plural, one {# field} other {# fields}}"),
                                 {{"Count", fields}}));
    }

    if (files > 0) {
        Join(title, Text::Format(Loc("EditorAgent.Changes.Files",
                                     "{Count, plural, one {# file} other {# files}}"),
                                 {{"Count", files}}));
    }

    return title.IsEmpty() ? Text(Loc("EditorAgent.Changes.Nothing", "No change remains"))
                           : Text::Format(Loc("EditorAgent.Changes.Title", "{What} changed"),
                                          {{"What", title}});
}

Text ChangesDetail(const AgentChangeSummary& summary, bool reverted) noexcept {
    const usize undone =
        summary.Count(AgentChangeState::Reversed) + summary.Count(AgentChangeState::Undone);
    const usize lines = summary.LineCount();
    const bool isKnown = summary.Count(AgentChangeState::Unknown) < lines;
    if (isKnown ? undone == lines : reverted) {
        return Loc("EditorAgent.Changes.Undone", "Undone");
    }

    return undone > 0 ? Text(Loc("EditorAgent.Changes.PartlyUndone", "Partly undone")) : Text();
}

Text ChangeText(const AgentChangeLine& line) noexcept {
    const AgentLevelChange& change = *line.last;
    const Text part = Text::FromValue(change.part.View());
    switch (change.kind) {
    case AgentLevelChangeKind::Edited: {
        const Text field = Text::FromValue(change.field.View());
        const Text before = Text::FromValue(line.first->before.View());
        const Text after = Text::FromValue(change.after.View());
        return change.part.IsEmpty()
                   ? Text::Format(Loc("EditorAgent.Changes.Field", "{Field}: {Before} → {After}"),
                                  {{"Field", field}, {"Before", before}, {"After", after}})
                   : Text::Format(
                         Loc("EditorAgent.Changes.PartField",
                             "{Part} / {Field}: {Before} → {After}"),
                         {{"Part", part}, {"Field", field}, {"Before", before}, {"After", after}});
    }
    case AgentLevelChangeKind::Created:
        return Text::Format(Loc("EditorAgent.Changes.PartAdded", "Added {Part}"), {{"Part", part}});
    case AgentLevelChangeKind::Deleted:
        return Text::Format(Loc("EditorAgent.Changes.PartRemoved", "Removed {Part}"),
                            {{"Part", part}});
    case AgentLevelChangeKind::Attached:
        break;
    }

    return change.part.IsEmpty()
               ? Text(Loc("EditorAgent.Changes.Attached", "Moved to another parent"))
               : Text::Format(
                     Loc("EditorAgent.Changes.PartAttached", "Moved {Part} to another parent"),
                     {{"Part", part}});
}

Text ChangeKindText(AgentLevelChangeKind kind) noexcept {
    switch (kind) {
    case AgentLevelChangeKind::Created:
        return Loc("EditorAgent.Changes.Created", "New");
    case AgentLevelChangeKind::Deleted:
        return Loc("EditorAgent.Changes.Deleted", "Deleted");
    case AgentLevelChangeKind::Edited:
    case AgentLevelChangeKind::Attached:
        break;
    }

    return Text();
}

Text ChangeStateText(AgentChangeState state) noexcept {
    switch (state) {
    case AgentChangeState::Unknown:
        return Loc("EditorAgent.Changes.StateTooOld", "Too old to undo");
    case AgentChangeState::Applied:
        break;
    case AgentChangeState::Reversed:
    case AgentChangeState::Undone:
        return Loc("EditorAgent.Changes.Undone", "Undone");
    case AgentChangeState::EditedLater:
        return Loc("EditorAgent.Changes.StateEdited", "Edited later");
    case AgentChangeState::RemovedLater:
        return Loc("EditorAgent.Changes.StateRemoved", "Deleted later");
    case AgentChangeState::ObjectKept:
        return Loc("EditorAgent.Changes.StateKept", "In use, so it stays");
    }

    return Text();
}

Text ChangesBlockText(AgentReversalBlock block, const AgentChangeSummary& summary) noexcept {
    switch (block) {
    case AgentReversalBlock::None:
        break;
    case AgentReversalBlock::OtherLevel:
        return Loc("EditorAgent.Changes.OtherLevel",
                   "The level was opened again after these changes, so they can no longer be "
                   "undone here.");
    case AgentReversalBlock::TooOld:
        return Loc("EditorAgent.Changes.TooOld",
                   "These changes are no longer in the undo history.");
    case AgentReversalBlock::GameRunning:
        return Loc("EditorAgent.Changes.GameRunning", "Stop the game to undo or redo changes.");
    case AgentReversalBlock::UserEditing:
        return Loc("EditorAgent.Changes.UserEditing", "Finish the edit in progress first.");
    case AgentReversalBlock::ReadOnly:
        return Loc("EditorAgent.Changes.ReadOnly", "The level is read-only.");
    case AgentReversalBlock::ChatWorking:
        return Loc("EditorAgent.Changes.ChatWorking",
                   "The agent is working. Wait until it is done, or stop it.");
    }

    if (summary.Count(AgentChangeState::Applied) > 0) {
        return Text();
    }

    return summary.Count(AgentChangeState::Undone) > 0
               ? Loc("EditorAgent.Changes.UndoneByHistory",
                     "You took these changes back with Undo. Redo in the Edit menu brings them "
                     "back.")
               : Loc("EditorAgent.Changes.AllKept",
                     "Everything here was changed again later, so there is nothing to undo.");
}

Text ChangedFileStateText(AgentFileState state) noexcept {
    switch (state) {
    case AgentFileState::Applied:
        break;
    case AgentFileState::Reverted:
        return Loc("EditorAgent.Changes.FileReverted", "Reverted");
    case AgentFileState::Changed:
        return Loc("EditorAgent.Changes.FileEdited", "Changed later");
    case AgentFileState::NotKept:
        return Loc("EditorAgent.Changes.FileNotKept", "Not kept");
    case AgentFileState::Outside:
        return Loc("EditorAgent.Changes.FileOutside", "Outside the project");
    case AgentFileState::Unreadable:
        return Loc("EditorAgent.Changes.FileUnreadable", "Could not be read");
    }

    return Text();
}

Text ChangedFileToolTip(AgentFileState state) noexcept {
    switch (state) {
    case AgentFileState::Applied:
        return Loc("EditorAgent.Changes.RevertToolTip",
                   "Put the file back as it was before this answer. This is not in the undo "
                   "history, but you can reapply the change here.");
    case AgentFileState::Reverted:
        return Loc("EditorAgent.Changes.ReapplyToolTip", "Write the change to the file again.");
    case AgentFileState::Changed:
        return Loc("EditorAgent.Changes.FileEditedToolTip",
                   "The file was changed after this answer. Reverting it would lose that change.");
    case AgentFileState::NotKept:
        return Loc("EditorAgent.Changes.FileNotKeptToolTip",
                   "The whole content before the change is not kept: the file is too large, the "
                   "chat holds too much, or the agent did not send it.");
    case AgentFileState::Outside:
        return Loc("EditorAgent.Changes.FileOutsideToolTip",
                   "The editor only writes files in the project folder.");
    case AgentFileState::Unreadable:
        return Loc("EditorAgent.Changes.FileUnreadableToolTip",
                   "The file is missing, in use, or not UTF-8 text.");
    }

    return Text();
}

} // namespace rocks::editor
