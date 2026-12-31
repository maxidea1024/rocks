#include "AssistantText.h"

#include "AgentChatLevelEdits.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Core/Time/DateTime.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::editor {

namespace {

constexpr uint64 SecondMilliseconds = 1000;
constexpr uint64 MinuteSeconds = 60;
constexpr uint64 TenSeconds = 10;

Text SaidBy(StringView text) noexcept {
    return Text::FromValue(text);
}

// subject가 있으면 with에 넣고 없으면 without이다.
Text WithSubject(const Text& with, const Text& without, StringView subject) noexcept {
    return subject.IsEmpty() ? without.Clone() : Text::Format(with, {{"Subject", SaidBy(subject)}});
}

Text LevelToolTitle(const AgentChatTool& tool) noexcept {
    const StringView name = tool.name.View();
    const StringView subject = tool.subject.View();
    if (name == "state") {
        return Loc("EditorAgent.Tool.State", "Look at the level");
    }

    if (name == "find") {
        return WithSubject(Loc("EditorAgent.Tool.FindSubject", "Find {Subject}"),
                           Loc("EditorAgent.Tool.Find", "Find objects"), subject);
    }

    if (name == "get") {
        return tool.count == 0
                   ? Text(Loc("EditorAgent.Tool.Get", "Read objects"))
                   : Text::Format(Loc("EditorAgent.Tool.GetCount",
                                      "Read {Count, plural, one {# object} other {# objects}}"),
                                  {{"Count", tool.count}});
    }

    if (name == "edit") {
        if (!subject.IsEmpty()) {
            return SaidBy(subject);
        }

        return tool.count == 0
                   ? Text(Loc("EditorAgent.Tool.Edit", "Change the level"))
                   : Text::Format(Loc("EditorAgent.Tool.EditCount",
                                      "Make {Count, plural, one {# change} other {# changes}} "
                                      "to the level"),
                                  {{"Count", tool.count}});
    }

    if (name == "select") {
        return tool.count == 0
                   ? Text(Loc("EditorAgent.Tool.Select", "Change the selection"))
                   : Text::Format(Loc("EditorAgent.Tool.SelectCount",
                                      "Select {Count, plural, one {# object} other {# objects}}"),
                                  {{"Count", tool.count}});
    }

    if (name == "undo") {
        return Loc("EditorAgent.Tool.Undo", "Undo changes to the level");
    }

    if (name == "assets") {
        return WithSubject(Loc("EditorAgent.Tool.AssetsSubject", "Find assets: {Subject}"),
                           Loc("EditorAgent.Tool.Assets", "Find assets"), subject);
    }

    if (name == "log") {
        return Loc("EditorAgent.Tool.Log", "Read the output log");
    }

    if (name == "view") {
        return Loc("EditorAgent.Tool.View", "Look through the viewport");
    }

    return SaidBy(name);
}

} // namespace

Text AssistantText::ToolTitle(const AgentChatTool& tool) noexcept {
    if (tool.kind == AgentChatToolKind::Level) {
        return LevelToolTitle(tool);
    }

    if (!tool.title.IsEmpty()) {
        return SaidBy(tool.title.View());
    }

    const StringView subject = tool.subject.View();
    switch (tool.kind) {
    case AgentChatToolKind::Read:
        return WithSubject(Loc("EditorAgent.Tool.ReadFile", "Read {Subject}"),
                           Loc("EditorAgent.Tool.Read", "Read a file"), subject);
    case AgentChatToolKind::Search:
        return WithSubject(Loc("EditorAgent.Tool.SearchFor", "Search for {Subject}"),
                           Loc("EditorAgent.Tool.Search", "Search files"), subject);
    case AgentChatToolKind::Edit:
        return WithSubject(Loc("EditorAgent.Tool.EditFile", "Edit {Subject}"),
                           Loc("EditorAgent.Tool.EditAFile", "Edit a file"), subject);
    case AgentChatToolKind::Delete:
        return WithSubject(Loc("EditorAgent.Tool.DeleteFile", "Delete {Subject}"),
                           Loc("EditorAgent.Tool.Delete", "Delete a file"), subject);
    case AgentChatToolKind::Move:
        return WithSubject(Loc("EditorAgent.Tool.MoveFile", "Move {Subject}"),
                           Loc("EditorAgent.Tool.Move", "Move a file"), subject);
    case AgentChatToolKind::Command:
        return WithSubject(Loc("EditorAgent.Tool.RunCommand", "Run {Subject}"),
                           Loc("EditorAgent.Tool.Run", "Run a command"), subject);
    case AgentChatToolKind::Fetch:
        return WithSubject(Loc("EditorAgent.Tool.FetchPage", "Open {Subject}"),
                           Loc("EditorAgent.Tool.Fetch", "Search the web"), subject);
    case AgentChatToolKind::Think:
        return Loc("EditorAgent.Tool.Think", "Think");
    case AgentChatToolKind::Level:
    case AgentChatToolKind::Other:
        break;
    }

    return tool.name.IsEmpty() ? Text(Loc("EditorAgent.Tool.Unnamed", "Use a tool"))
                               : SaidBy(tool.name.View());
}

Text AssistantText::ToolName(const AgentChatTool& tool) noexcept {
    return tool.kind == AgentChatToolKind::Level
               ? Text::Format(Loc("EditorAgent.Tool.LevelName", "Rocks Strata: {Name}"),
                              {{"Name", SaidBy(tool.name.View())}})
               : SaidBy(tool.name.View());
}

Text AssistantText::ToolState(AgentChatToolState state) noexcept {
    switch (state) {
    case AgentChatToolState::Waiting:
        return Loc("EditorAgent.ToolState.Waiting", "Waits for your answer");
    case AgentChatToolState::Running:
        return Loc("EditorAgent.ToolState.Running", "Working");
    case AgentChatToolState::Done:
        return Loc("EditorAgent.ToolState.Done", "Done");
    case AgentChatToolState::Failed:
        return Loc("EditorAgent.ToolState.Failed", "Failed");
    case AgentChatToolState::Declined:
        return Loc("EditorAgent.ToolState.Declined", "You did not allow this");
    case AgentChatToolState::Cancelled:
        return Loc("EditorAgent.ToolState.Cancelled", "Stopped");
    case AgentChatToolState::Unknown:
        break;
    }

    return Loc("EditorAgent.ToolState.Unknown", "The agent did not tell the result");
}

AssistantText::Mark AssistantText::ToolMark(AgentChatToolState state) noexcept {
    switch (state) {
    case AgentChatToolState::Waiting:
        return {assistant_icons::Mode, AssistantStyle::Slot(ui::ThemeSlot::Warning)};
    case AgentChatToolState::Running:
        return {};
    case AgentChatToolState::Done:
        return {assistant_icons::Done, AssistantStyle::Slot(ui::ThemeSlot::Success)};
    case AgentChatToolState::Failed:
        return {assistant_icons::Failed, AssistantStyle::Slot(ui::ThemeSlot::Error)};
    case AgentChatToolState::Declined:
    case AgentChatToolState::Cancelled:
        return {assistant_icons::Failed, AssistantStyle::Dim()};
    case AgentChatToolState::Unknown:
        break;
    }

    return {assistant_icons::Question, AssistantStyle::Dim()};
}

StringView AssistantText::FailureLine(const AgentChatTool& tool) noexcept {
    if (tool.state != AgentChatToolState::Failed) {
        return {};
    }

    const StringView output = tool.output.View().TrimAscii();
    const usize end = output.Find("\n");
    return end == StringView::NotFound ? output : output.SliceBytes(0, end).TrimAscii();
}

Text AssistantText::Duration(uint64 started, uint64 ended) noexcept {
    if (started == 0 || ended < started) {
        return Text();
    }

    const uint64 seconds = (ended - started) / SecondMilliseconds;
    if (seconds == 0) {
        return Loc("EditorAgent.Duration.Short", "<1s");
    }

    if (seconds < MinuteSeconds) {
        return Text::Format(Loc("EditorAgent.Duration.Seconds", "{Seconds}s"),
                            {{"Seconds", seconds}});
    }

    const uint64 rest = seconds % MinuteSeconds;
    return Text::Format(rest < TenSeconds
                            ? Loc("EditorAgent.Duration.MinutesPadded", "{Minutes}m 0{Seconds}s")
                            : Loc("EditorAgent.Duration.Minutes", "{Minutes}m {Seconds}s"),
                        {{"Minutes", seconds / MinuteSeconds}, {"Seconds", rest}});
}

Text AssistantText::TurnDetails(const AgentChatTurn& turn) noexcept {
    const Text duration = Duration(turn.started, turn.ended);
    const Text when =
        duration.IsEmpty()
            ? Text::Format(Loc("EditorAgent.Turn.When", "{When, date, medium} {When, time, short}"),
                           {{"When", turn.when}})
            : Text::Format(Loc("EditorAgent.Turn.WhenAndDuration",
                               "{When, date, medium} {When, time, short}\nTook {Duration}"),
                           {{"When", turn.when}, {"Duration", duration}});
    if (turn.tokens.read == 0 && turn.tokens.written == 0) {
        return when.Clone();
    }

    return Text::Format(Loc("EditorAgent.Turn.Details",
                            "{When}\n{Read, number} tokens read ({Cached, number} from cache)\n"
                            "{Written, number} tokens written"),
                        {{"When", when},
                         {"Read", turn.tokens.read},
                         {"Cached", turn.tokens.cached},
                         {"Written", turn.tokens.written}});
}

Text AssistantText::Problem(AgentChatProblem problem) noexcept {
    switch (problem) {
    case AgentChatProblem::None:
        break;
    case AgentChatProblem::TurnedOff:
        return Loc("EditorAgent.Problem.TurnedOff",
                   "This project turns the EditorAgent plugin off.");
    case AgentChatProblem::NotListening:
        return Loc("EditorAgent.Problem.NotListening",
                   "This editor cannot accept agents. See the output log for the reason.");
    case AgentChatProblem::BridgeMissing:
        return Loc("EditorAgent.Problem.BridgeMissing",
                   "The RocksAgent program was not found next to the editor. Build RocksStrata "
                   "again.");
    case AgentChatProblem::NotInstalled:
        return Loc("EditorAgent.Problem.NotInstalled",
                   "The agent program was not found on this computer.");
    case AgentChatProblem::NotAllowed:
        return Loc("EditorAgent.Problem.NotAllowed",
                   "Rocks Strata has not run this program for this project before.");
    case AgentChatProblem::Failed:
        return Loc("EditorAgent.Problem.Failed",
                   "The agent could not be started. See the output log for the reason.");
    }

    return Text();
}

Text AssistantText::Access(AgentChatAccess access, StringView agent) noexcept {
    switch (access) {
    case AgentChatAccess::Open:
        break;
    case AgentChatAccess::OtherEditor:
        return Loc("EditorAgent.Access.OtherEditor",
                   "Another editor is using this chat. You can only read it here.");
    case AgentChatAccess::NewerVersion:
        return Loc("EditorAgent.Access.NewerVersion",
                   "A newer version of the editor wrote this chat. You can only read it here.");
    case AgentChatAccess::Unreadable:
        return Loc("EditorAgent.Access.Unreadable", "The record of this chat could not be read.");
    case AgentChatAccess::OtherAgent:
        return Text::Format(Loc("EditorAgent.Access.OtherAgent",
                                "This chat was with {Agent}, which is not available now."),
                            {{"Agent", SaidBy(agent)}});
    }

    return Text();
}

Text AssistantText::FaultTitle(const AgentChatEntry& entry, StringView agent) noexcept {
    const Text name = SaidBy(agent);
    switch (entry.fault) {
    case AgentChatFault::None:
    case AgentChatFault::Reported:
        break;
    case AgentChatFault::NoEditor:
        return Loc("EditorAgent.Fault.NoEditor", "The agent could not connect to this editor");
    case AgentChatFault::Forgot:
        return Loc("EditorAgent.Fault.Forgot", "The agent does not remember the earlier chat");
    case AgentChatFault::SignIn:
        return Text::Format(Loc("EditorAgent.Fault.SignIn", "Sign in to {Agent}"),
                            {{"Agent", name}});
    case AgentChatFault::StoppedEarly:
        return Loc("EditorAgent.Fault.StoppedEarly", "The agent stopped before it finished");
    case AgentChatFault::NotChanged:
        return Loc("EditorAgent.Fault.NotChanged", "The agent did not accept your choice");
    case AgentChatFault::NotStarted:
        return Text::Format(Loc("EditorAgent.Fault.NotStarted", "{Agent} did not start"),
                            {{"Agent", name}});
    case AgentChatFault::Ended:
        return Text::Format(Loc("EditorAgent.Fault.Ended", "{Agent} ended before it answered"),
                            {{"Agent", name}});
    case AgentChatFault::PicturesDropped:
        return Loc("EditorAgent.Fault.PicturesDropped", "The pictures were not sent");
    case AgentChatFault::NotOffered:
        return Loc("EditorAgent.Fault.NotOffered", "A choice you made before is not offered now");
    case AgentChatFault::Damaged:
        return Loc("EditorAgent.Fault.Damaged", "A part of this chat could not be read");
    }

    return Loc("EditorAgent.Fault.Reported", "Something went wrong");
}

Text AssistantText::FaultHelp(const AgentChatEntry& entry, StringView agent) noexcept {
    switch (entry.fault) {
    case AgentChatFault::NoEditor:
        return Loc("EditorAgent.FaultHelp.NoEditor",
                   "It cannot see or change the level. Reconnect to start its program again.");
    case AgentChatFault::Forgot:
        return Loc("EditorAgent.FaultHelp.Forgot",
                   "Your next message starts a new session. The messages above stay here, but the "
                   "agent has not read them.");
    case AgentChatFault::SignIn:
        return Text::Format(
            Loc("EditorAgent.FaultHelp.SignIn",
                "Sign in with {Agent} in a terminal, then send your message again."),
            {{"Agent", SaidBy(agent)}});
    case AgentChatFault::NotStarted:
        return Loc("EditorAgent.FaultHelp.NotStarted",
                   "Check that the program is installed and runs in a terminal.");
    case AgentChatFault::Ended:
        return Loc("EditorAgent.FaultHelp.Ended",
                   "The chat is kept. Send your message again to continue it.");
    case AgentChatFault::PicturesDropped:
        return Text::Format(Loc("EditorAgent.FaultHelp.PicturesDropped",
                                "{Agent} does not take pictures. It was told what they show."),
                            {{"Agent", SaidBy(agent)}});
    case AgentChatFault::NotOffered:
        return Text::Format(
            Loc("EditorAgent.FaultHelp.NotOffered", "{Agent} uses its default instead."),
            {{"Agent", SaidBy(agent)}});
    case AgentChatFault::Damaged:
        return Loc("EditorAgent.FaultHelp.Damaged",
                   "The rest is shown. The editor may have closed while it was writing.");
    case AgentChatFault::None:
    case AgentChatFault::Reported:
    case AgentChatFault::StoppedEarly:
    case AgentChatFault::NotChanged:
        break;
    }

    return Text();
}

Text AssistantText::OptionName(const AgentChatOption& option) noexcept {
    if (!option.name.IsEmpty()) {
        return SaidBy(option.name.View());
    }

    if (option.id.View() == AgentChatLevelEdits::Option) {
        return Loc("EditorAgent.Option.LevelEdits", "Level Edits");
    }

    switch (option.kind) {
    case AgentChatOptionKind::Mode:
        return Loc("EditorAgent.Option.Mode", "Mode");
    case AgentChatOptionKind::Model:
        return Loc("EditorAgent.Option.Model", "Model");
    case AgentChatOptionKind::Effort:
        return Loc("EditorAgent.Option.Effort", "Effort");
    case AgentChatOptionKind::Other:
        break;
    }

    return SaidBy(option.id.View());
}

Text AssistantText::ChoiceName(const AgentChatOption& option,
                               const AgentChatChoice& choice) noexcept {
    if (!choice.name.IsEmpty()) {
        return SaidBy(choice.name.View());
    }

    const StringView value = choice.value.View();
    if (option.id.View() == AgentChatLevelEdits::Option) {
        return value == AgentChatLevelEdits::Ask
                   ? Text(Loc("EditorAgent.LevelEdits.Ask", "Ask"))
                   : Text(Loc("EditorAgent.LevelEdits.Allow", "Allow"));
    }

    if (option.id.View() == AgentChatMode::Option) {
        if (value == AgentChatMode::Manual) {
            return Loc("EditorAgent.Mode.Manual", "Manual");
        }

        if (value == AgentChatMode::Level) {
            return Loc("EditorAgent.Mode.Level", "Edit level");
        }

        if (value == AgentChatMode::Files) {
            return Loc("EditorAgent.Mode.Files", "Accept edits");
        }

        if (value == AgentChatMode::Plan) {
            return Loc("EditorAgent.Mode.Plan", "Plan");
        }

        if (value == AgentChatMode::Auto) {
            return Loc("EditorAgent.Mode.Auto", "Auto");
        }

        if (value == AgentChatMode::Bypass) {
            return Loc("EditorAgent.Mode.Bypass", "Bypass permissions");
        }
    }

    return SaidBy(value);
}

Text AssistantText::OptionNote(const AgentChatOption& option) noexcept {
    return option.kind == AgentChatOptionKind::Mode
               ? Text(Loc("EditorAgent.Option.ModeNote",
                          "Mode: what the agent may do without asking. What you allowed in the "
                          "agent's own settings runs without asking in every mode."))
               : OptionName(option);
}

Text AssistantText::ChoiceNote(const AgentChatOption& option,
                               const AgentChatChoice& choice) noexcept {
    if (!choice.note.IsEmpty()) {
        return SaidBy(choice.note.View());
    }

    const StringView value = choice.value.View();
    if (option.id.View() == AgentChatLevelEdits::Option) {
        return value == AgentChatLevelEdits::Ask
                   ? Text(Loc("EditorAgent.LevelEditsNote.Ask", "Asks before each change"))
                   : Text(Loc("EditorAgent.LevelEditsNote.Allow", "You can undo the changes"));
    }

    if (option.id.View() != AgentChatMode::Option) {
        return Text();
    }

    if (value == AgentChatMode::Manual) {
        return Loc("EditorAgent.ModeNote.Manual", "Asks before each change");
    }

    if (value == AgentChatMode::Level) {
        return Loc("EditorAgent.ModeNote.Level", "Changes the level, asks about files");
    }

    if (value == AgentChatMode::Files) {
        return Loc("EditorAgent.ModeNote.Files", "Changes the level and text files");
    }

    if (value == AgentChatMode::Plan) {
        return Loc("EditorAgent.ModeNote.Plan", "Makes a plan, changes nothing");
    }

    if (value == AgentChatMode::Auto) {
        return Loc("EditorAgent.ModeNote.Auto", "The agent decides when to ask");
    }

    return value == AgentChatMode::Bypass
               ? Text(Loc("EditorAgent.ModeNote.Bypass", "Never asks, runs any command"))
               : Text();
}

ui::VectorImageKey AssistantText::OptionIcon(AgentChatOptionKind kind) noexcept {
    switch (kind) {
    case AgentChatOptionKind::Mode:
        return assistant_icons::Mode;
    case AgentChatOptionKind::Model:
        return assistant_icons::Model;
    case AgentChatOptionKind::Effort:
        return assistant_icons::Effort;
    case AgentChatOptionKind::Other:
        break;
    }

    return ui::icons::Settings;
}

Text AssistantText::RequestTitle(const AgentChatRequest& request, StringView agent) noexcept {
    const Text name = SaidBy(agent);
    switch (request.kind) {
    case AgentChatRequestKind::Command:
        return Text::Format(Loc("EditorAgent.Request.Command", "{Agent} wants to run a command"),
                            {{"Agent", name}});
    case AgentChatRequestKind::FileEdit:
        return Text::Format(Loc("EditorAgent.Request.Files",
                                "{Agent} wants to change {Count, plural, one {a file} other {# "
                                "files}}"),
                            {{"Agent", name}, {"Count", request.files.Size()}});
    case AgentChatRequestKind::Level:
        return Text::Format(Loc("EditorAgent.Request.Level", "{Agent} wants to change the level"),
                            {{"Agent", name}});
    case AgentChatRequestKind::Plan:
        return Text::Format(Loc("EditorAgent.Request.Plan", "{Agent} made a plan"),
                            {{"Agent", name}});
    case AgentChatRequestKind::Question:
        return Text::Format(
            Loc("EditorAgent.Request.Question",
                "{Agent} has {Count, plural, one {a question} other {# questions}}"),
            {{"Agent", name}, {"Count", request.questions.Size()}});
    case AgentChatRequestKind::Other:
        break;
    }

    return Text::Format(Loc("EditorAgent.Request.Other", "{Agent} asks: {Title}"),
                        {{"Agent", name}, {"Title", SaidBy(request.title.View())}});
}

Text AssistantText::AnswerName(const AgentChatRequest& request,
                               const AgentChatAnswer& answer) noexcept {
    if (!answer.name.IsEmpty()) {
        return SaidBy(answer.name.View());
    }

    const AgentChatRequestKind kind = request.kind;
    switch (answer.role) {
    case AgentChatAnswerRole::AllowOnce:
        if (kind == AgentChatRequestKind::Plan) {
            return Loc("EditorAgent.Answer.ApprovePlan", "Approve");
        }

        if (kind == AgentChatRequestKind::Question) {
            return Loc("EditorAgent.Answer.SendAnswers", "Send");
        }

        return Loc("EditorAgent.Answer.AllowOnce", "Allow once");
    case AgentChatAnswerRole::AllowInChat:
        if (kind == AgentChatRequestKind::Command) {
            return Loc("EditorAgent.Answer.AllowCommand", "Allow this command in this chat");
        }

        if (kind == AgentChatRequestKind::FileEdit) {
            return Loc("EditorAgent.Answer.AllowFiles", "Allow file edits in this chat");
        }

        if (kind == AgentChatRequestKind::Level) {
            return Loc("EditorAgent.Answer.AllowLevel", "Allow level edits in this chat");
        }

        return Loc("EditorAgent.Answer.AllowInChat", "Allow in this chat");
    case AgentChatAnswerRole::Reject:
        if (kind == AgentChatRequestKind::Plan) {
            return Loc("EditorAgent.Answer.KeepPlanning", "Keep planning");
        }

        if (kind == AgentChatRequestKind::Question) {
            return Loc("EditorAgent.Answer.Skip", "Skip");
        }

        return Loc("EditorAgent.Answer.Deny", "Deny");
    case AgentChatAnswerRole::Other:
        break;
    }

    return SaidBy(answer.id.View());
}

Text AssistantText::Decision(const AgentChatDecision& decision) noexcept {
    const bool asks = decision.kind == AgentChatRequestKind::Question;
    const bool plans = decision.kind == AgentChatRequestKind::Plan;
    switch (decision.outcome) {
    case AgentChatOutcome::Withdrawn:
        return Loc("EditorAgent.Decision.Withdrawn", "This ended before you answered");
    case AgentChatOutcome::Declined:
        return asks    ? Loc("EditorAgent.Decision.Skipped", "You skipped the question")
               : plans ? Loc("EditorAgent.Decision.KeptPlanning", "You asked for a better plan")
                       : Loc("EditorAgent.Decision.Declined", "You did not allow this");
    case AgentChatOutcome::Allowed:
    case AgentChatOutcome::AllowedInChat:
        break;
    }

    if (asks) {
        return Loc("EditorAgent.Decision.Answered", "You answered");
    }

    if (plans) {
        return Loc("EditorAgent.Decision.Approved", "You approved the plan");
    }

    if (!decision.answer.IsEmpty()) {
        return Text::Format(Loc("EditorAgent.Decision.Chose", "You chose \"{Answer}\""),
                            {{"Answer", SaidBy(decision.answer.View())}});
    }

    return decision.outcome == AgentChatOutcome::AllowedInChat
               ? Loc("EditorAgent.Decision.AllowedInChat", "You allowed this in this chat")
               : Loc("EditorAgent.Decision.Allowed", "You allowed this once");
}

AssistantText::Mark AssistantText::DecisionMark(AgentChatOutcome outcome) noexcept {
    const bool allowed =
        outcome == AgentChatOutcome::Allowed || outcome == AgentChatOutcome::AllowedInChat;
    return {allowed ? assistant_icons::Done : assistant_icons::Failed, AssistantStyle::Dim()};
}

Text AssistantText::MayNotSend() noexcept {
    return Loc("EditorAgent.Turn.MayNotSend", "Wait until the agent is done, or stop it");
}

Text AssistantText::ChatTitle(const AgentChatSession& chat) noexcept {
    const StringView title = chat.Chat() != nullptr && !chat.Chat()->Title().IsEmpty()
                                 ? chat.Chat()->Title()
                                 : chat.Record().title.View();
    return title.IsEmpty() ? Text(Loc("EditorAgent.Chat.Untitled", "New Chat")) : SaidBy(title);
}

ui::VectorImageKey AssistantText::AttachmentIcon(AgentChatAttachmentKind kind) noexcept {
    switch (kind) {
    case AgentChatAttachmentKind::Asset:
        return assistant_icons::Asset;
    case AgentChatAttachmentKind::File:
        return ui::icons::Edit;
    case AgentChatAttachmentKind::Image:
        return assistant_icons::Attach;
    case AgentChatAttachmentKind::Log:
        return ui::icons::OutputLog;
    case AgentChatAttachmentKind::Element:
        return assistant_icons::Question;
    case AgentChatAttachmentKind::Actor:
        break;
    }

    return assistant_icons::Object;
}

} // namespace rocks::editor
