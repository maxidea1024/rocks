#include "AgentChatPanel.h"

#include "EditorAgentLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/ColorRef.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ChatPadding = 8.0f;
constexpr float ChatGap = 8.0f;
constexpr float ChatBubbleRadius = 4.0f;
constexpr float ChatInputHeight = 72.0f;
constexpr float ChatAgentWidth = 160.0f;
// 남은 거리가 이 값 이하면 맨 아래를 보고 있는 것이다.
constexpr float ChatFollowDistance = 4.0f;
constexpr bool WrapToWidth = true;

constexpr TextLiteral SendText = Loc("EditorAgent.Chat.Send", "Send");
constexpr TextLiteral StopText = Loc("EditorAgent.Chat.Stop", "Stop");

Text ProblemText(AgentChatProblem problem) noexcept {
    switch (problem) {
    case AgentChatProblem::None:
        break;
    case AgentChatProblem::TurnedOff:
        return Loc("EditorAgent.Chat.Problem.TurnedOff",
                   "This project turns the EditorAgent plugin off.");
    case AgentChatProblem::NotListening:
        return Loc("EditorAgent.Chat.Problem.NotListening",
                   "This editor cannot accept agents. See the output log for the reason.");
    case AgentChatProblem::BridgeMissing:
        return Loc("EditorAgent.Chat.Problem.BridgeMissing",
                   "The RocksAgent program was not found next to the editor. Build RocksStrata "
                   "again.");
    case AgentChatProblem::Failed:
        return Loc("EditorAgent.Chat.Problem.Failed",
                   "The agent could not be started. See the output log for the reason.");
    }

    return Text();
}

} // namespace

AgentChatPanel::AgentChatPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               ui::Platform platform, AgentChat& chat,
                               AgentChatSelection& agents) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      chat_(chat), agents_(agents), requestButtons_(allocator), rows_(allocator) {
}

AgentChatPanel::~AgentChatPanel() noexcept = default;

Result<void> AgentChatPanel::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto list = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    auto padded = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto statusFrame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!stack || !list || !scroll || !padded || !statusFrame) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto bar = MakeBar();
    auto request = MakeRequest();
    auto input = MakeInput();
    auto status = MakeWrappedLabel(Text(), ui::SmallFontSize);
    auto hint = MakeWrappedLabel(
        Loc("EditorAgent.Chat.Hint",
            "Ask about the open level or tell the agent what to change. It edits the level right "
            "away, and undo takes an edit back. It cannot save."),
        ui::NormalFontSize);
    if (!bar || !request || !input || !status || !hint) {
        return Result<void>::Failure(!bar       ? bar.Error()
                                     : !request ? request.Error()
                                     : !input   ? input.Error()
                                     : !status  ? status.Error()
                                                : hint.Error());
    }

    status_ = status.Value();
    status_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});

    list_ = list.Value();
    scroll_ = scroll.Value();
    hint_ = hint.Value();
    hint_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    scroll_->SetClipToBounds(true);
    scroll_->SetOnUserScrolled(Delegate<void(float)>::CreateRaw(this, &AgentChatPanel::OnScrolled));
    Result<void> built = list_->SetSpacing(ChatGap);
    if (built) {
        built = list_->TryAddSlot(hint_, {});
    }

    if (built) {
        built = padded.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = padded.Value()->SetPadding({ChatPadding, ChatPadding, ChatPadding, ChatPadding});
    }

    if (built) {
        built = padded.Value()->TryAddChild(list_);
    }

    if (built) {
        built = scroll_->TryAddChild(padded.Value());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(bar.Value(), {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(scroll_, ui::Fill(1));
    }

    if (built) {
        built = stack.Value()->TryAddSlot(request.Value(), {});
    }

    if (built) {
        built = statusFrame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = statusFrame.Value()->SetPadding({ChatPadding, ChatPadding, ChatPadding, 0});
    }

    if (built) {
        built = statusFrame.Value()->TryAddChild(status_);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(statusFrame.Value(), {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(input.Value(), {});
    }

    if (built) {
        built = TryAddChild(stack.Value());
    }

    if (built) {
        stack_ = stack.Value();
        Refresh();
    }

    return built;
}

Result<SharedPtr<ui::TextLabel>> AgentChatPanel::MakeWrappedLabel(const Text& text,
                                                                  float fontSize) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(text), fontSize);
    if (!label) {
        return label;
    }

    auto wrapped =
        label.Value()->SetLayoutOptions(0, rocks::text::TextAlignment::Left, WrapToWidth);
    return wrapped ? Move(label) : Result<SharedPtr<ui::TextLabel>>::Failure(wrapped.Error());
}

Result<SharedPtr<ui::Element>> AgentChatPanel::MakeBar() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto fresh = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto agents = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto agentsWidth = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!row || !frame || !fresh || !agents || !agentsWidth) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built =
        fresh.Value()->Initialize({.kind = ui::ActionButtonKind::Simple,
                                   .text = Loc("EditorAgent.Chat.New", "New Chat"),
                                   .icon = ui::icons::Plus,
                                   .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                       chat_.Clear();
                                       follow_ = true;
                                   })});
    if (built) {
        built = ui::SetTextToolTip(
            *fresh.Value(), allocator_, shaper_,
            Loc("EditorAgent.Chat.NewToolTip",
                "Clears this chat and starts a new one. Changes to the level stay."));
    }

    if (built) {
        agentBox_ = agents.Value();
        built = agentBox_->Initialize(
            {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [this](int32 index, StringView, ui::SelectionCause cause) noexcept {
                     if (cause != ui::SelectionCause::Direct && index >= 0) {
                         agents_.Choose(static_cast<usize>(index));
                     }
                 })});
    }

    if (built) {
        built = ui::SetTextToolTip(
            *agentBox_, allocator_, shaper_,
            Loc("EditorAgent.Chat.AgentToolTip",
                "The agent that answers. Choosing another one starts a new chat. Add your own "
                "agents in Editor Preferences under AI Agent."));
    }

    if (built) {
        built = agentsWidth.Value()->SetWidthOverride(ChatAgentWidth);
    }

    if (built) {
        built = agentsWidth.Value()->TryAddChild(agentBox_);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            agentsWidth.Value(), {.after = ChatGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(fresh.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = frame.Value()->SetPadding({ChatPadding, ChatPadding, ChatPadding, 0});
    }

    if (built) {
        built = frame.Value()->TryAddChild(row.Value());
    }

    return built ? Made::Success(frame.Value()) : Made::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> AgentChatPanel::MakeRequest() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto options = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!stack || !options || !frame) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto title = MakeWrappedLabel(Text(), ui::NormalFontSize);
    if (!title) {
        return Made::Failure(title.Error());
    }

    requestTitle_ = title.Value();
    requestOptions_ = options.Value();
    Result<void> built = stack.Value()->SetSpacing(ChatGap);
    if (built) {
        built = requestOptions_->SetSpacing(ChatGap * 0.5f);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(requestTitle_, {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(requestOptions_, {});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Header, ChatBubbleRadius));
    }

    if (built) {
        built = frame.Value()->SetPadding({ChatPadding, ChatPadding, ChatPadding, ChatPadding});
    }

    if (built) {
        built = frame.Value()->TryAddChild(stack.Value());
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    request_ = frame.Value();
    request_->SetVisibility(ui::Visibility::Collapsed);
    return Made::Success(request_);
}

Result<SharedPtr<ui::Element>> AgentChatPanel::MakeInput() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto send = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto input = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_,
                                                         /*multiline*/ true);
    if (!row || !frame || !box || !send || !input) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    input_ = input.Value();
    send_ = send.Value();
    Result<void> built = input_->Initialize({}, ui::NormalFontSize);
    if (built) {
        input_->Editor().SetOnKeyPreview(Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateRaw(
            this, &AgentChatPanel::PreviewKey));
        built = input_->Editor().SetHintText(
            Loc("EditorAgent.Chat.InputHint", "Message (Shift+Enter for a new line)"));
    }

    if (built) {
        built = input_->Editor().Label().SetLayoutOptions(0, rocks::text::TextAlignment::Left,
                                                          WrapToWidth);
    }

    if (built) {
        built = send_->Initialize(
            {.kind = ui::ActionButtonKind::Primary,
             .text = SendText,
             .onClicked = Delegate<void()>::CreateRaw(this, &AgentChatPanel::PressSend)});
    }

    if (built) {
        built = box.Value()->SetHeightOverride(ChatInputHeight);
    }

    if (built) {
        built = box.Value()->TryAddChild(input_);
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.after = ChatGap;
        built = row.Value()->TryAddSlot(box.Value(), slot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(send_, {.alignment = ui::StackAlignment::End});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = frame.Value()->SetPadding({ChatPadding, ChatPadding, ChatPadding, ChatPadding});
    }

    if (built) {
        built = frame.Value()->TryAddChild(row.Value());
    }

    return built ? Made::Success(frame.Value()) : Made::Failure(built.Error());
}

Result<void> AgentChatPanel::AddRow(const AgentChatEntry& entry) noexcept {
    Row row;
    row.number = entry.number;
    row.revision = entry.revision;
    const Text shown = TextOf(entry);
    if (entry.kind == AgentChatEntryKind::Agent) {
        auto view = SharedPtr<ui::MarkdownView>::TryMake(allocator_, allocator_, shaper_);
        if (!view) {
            return Result<void>::Failure(view.Error());
        }

        view.Value()->SetPlatform(platform_);
        view.Value()->SetSelectable(true);
        Result<void> built = view.Value()->Initialize({.font = {.size = ui::NormalFontSize}});
        if (built) {
            built = view.Value()->SetMarkdown(shown);
        }

        if (!built) {
            return built;
        }

        row.markdown = view.Value();
        row.element = view.Value();
    } else {
        const bool small = entry.kind == AgentChatEntryKind::Tool;
        auto label = MakeWrappedLabel(shown, small ? ui::SmallFontSize : ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        row.element = label.Value();
        if (entry.kind == AgentChatEntryKind::Tool) {
            label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
        } else if (entry.kind == AgentChatEntryKind::Error) {
            label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Error));
        } else {
            auto bubble = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
            if (!bubble) {
                return Result<void>::Failure(bubble.Error());
            }

            Result<void> built = bubble.Value()->SetStyleBrush(
                ui::StyleBrush::RoundedBox(ui::ThemeSlot::Header, ChatBubbleRadius));
            if (built) {
                built = bubble.Value()->SetPadding(
                    {ChatPadding, ChatPadding, ChatPadding, ChatPadding});
            }

            if (built) {
                built = bubble.Value()->TryAddChild(label.Value());
            }

            if (!built) {
                return built;
            }

            row.element = bubble.Value();
        }
    }

    const SharedPtr<ui::Element> element = row.element;
    if (auto kept = rows_.TryPushBack(Move(row)); !kept) {
        return kept;
    }

    auto added = list_->TryAddSlot(element, {});
    if (!added) {
        static_cast<void>(rows_.TryPopBack());
    }

    return added;
}

Result<void> AgentChatPanel::ShowRows() noexcept {
    const Span<const AgentChatEntry> entries = chat_.Entries();
    // 대화에서 빠진 것은 늘 앞쪽이다.
    while (!rows_.IsEmpty() && (entries.IsEmpty() || rows_[0].number < entries[0].number)) {
        static_cast<void>(list_->RemoveSlot(*rows_[0].element));
        if (auto removed = rows_.TryRemoveAt(0); !removed) {
            return removed;
        }
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const AgentChatEntry& entry = entries[index];
        if (index >= rows_.Size()) {
            if (auto added = AddRow(entry); !added) {
                return added;
            }

            continue;
        }

        Row& row = rows_[index];
        if (row.revision != entry.revision && row.markdown) {
            if (auto set = row.markdown->SetMarkdown(Text::FromValue(entry.text.View())); !set) {
                return set;
            }

            row.revision = entry.revision;
        }
    }

    return Result<void>::Success();
}

Text AgentChatPanel::TextOf(const AgentChatEntry& entry) const noexcept {
    const StringView said = entry.text.View();
    const Text agent = Text::FromValue(agents_.Chosen().name.View());
    const Text reason = Text::FromValue(said);
    switch (entry.fault) {
    case AgentChatFault::None:
    case AgentChatFault::Reported:
        break;
    case AgentChatFault::NoEditor:
        return Loc("EditorAgent.Chat.Fault.NoEditor",
                   "The agent could not connect to this editor. It cannot see or change the "
                   "level.");
    case AgentChatFault::Forgot:
        return Loc("EditorAgent.Chat.Fault.Forgot",
                   "The agent could not continue the earlier chat. It does not remember it.");
    case AgentChatFault::SignIn:
        return Text::Format(Loc("EditorAgent.Chat.Fault.SignIn",
                                "{Agent} needs you to sign in. Sign in with its own program in a "
                                "terminal, then send again. {Reason}"),
                            {{"Agent", agent}, {"Reason", reason}});
    case AgentChatFault::StoppedEarly:
        return Text::Format(Loc("EditorAgent.Chat.Fault.StoppedEarly",
                                "The agent stopped before it finished ({Reason})."),
                            {{"Reason", reason}});
    case AgentChatFault::NotStarted:
        return Text::Format(Loc("EditorAgent.Chat.Fault.NotStarted",
                                "{Agent} did not start. Check that it is installed and runs in a "
                                "terminal. {Reason}"),
                            {{"Agent", agent}, {"Reason", reason}});
    case AgentChatFault::Ended:
        return Text::Format(
            Loc("EditorAgent.Chat.Fault.Ended", "{Agent} ended before it answered. {Reason}"),
            {{"Agent", agent}, {"Reason", reason}});
    }

    return Text::FromValue(said);
}

Result<void> AgentChatPanel::ShowRequest() noexcept {
    const AgentChatRequest* const request = chat_.Request();
    const uint64 number = request != nullptr ? request->number : 0;
    if (number == shownRequest_) {
        return Result<void>::Success();
    }

    shownRequest_ = number;
    for (const SharedPtr<ui::ActionButton>& button : requestButtons_) {
        static_cast<void>(requestOptions_->RemoveSlot(*button));
    }

    requestButtons_.Clear();
    request_->SetVisibility(request != nullptr ? ui::Visibility::Visible
                                               : ui::Visibility::Collapsed);
    if (request == nullptr) {
        return Result<void>::Success();
    }

    Result<void> shown = ui::BindPlainLabel(
        *requestTitle_, shaper_,
        Text::Format(Loc("EditorAgent.Chat.Request", "{Agent} asks to run: {Action}"),
                     {{"Agent", Text::FromValue(agents_.Chosen().name.View())},
                      {"Action", Text::FromValue(request->title.View())}}),
        ui::NormalFontSize);
    for (usize index = 0; shown && index < request->options.Size(); ++index) {
        auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        // 앞의 물음에 두 번 답해 다음 물음까지 허락하지 않게 번호를 확인한다.
        shown = button.Value()->Initialize(
            {.text = Text::FromValue(request->options[index].View()),
             .onClicked = Delegate<void()>::CreateLambda([this, index, number]() noexcept {
                 const AgentChatRequest* const asked = chat_.Request();
                 if (asked != nullptr && asked->number == number) {
                     chat_.Answer(index);
                 }
             })});
        if (shown) {
            shown = requestOptions_->TryAddSlot(button.Value(), {});
        }

        if (shown) {
            shown = requestButtons_.TryPushBack(button.Value());
        }
    }

    return shown;
}

Result<void> AgentChatPanel::ShowAgents() noexcept {
    if (shownAgents_ == agents_.Revision()) {
        return Result<void>::Success();
    }

    shownAgents_ = agents_.Revision();
    Array<StringView> names(allocator_);
    for (const AgentChatAgent& agent : agents_.Agents()) {
        if (auto added = names.TryPushBack(agent.name.View()); !added) {
            return added;
        }
    }

    if (auto set = agentBox_->SetOptions(names.View()); !set || names.IsEmpty()) {
        return set;
    }

    return agentBox_->Select(static_cast<int32>(agents_.ChosenIndex()));
}

Text AgentChatPanel::StatusOf() const noexcept {
    if (chat_.Problem() != AgentChatProblem::None) {
        return ProblemText(chat_.Problem());
    }

    if (chat_.IsStopping()) {
        return Loc("EditorAgent.Chat.Status.Stopping",
                   "Stopping… Press Stop again to end the agent program.");
    }

    if (chat_.Request() != nullptr) {
        return Loc("EditorAgent.Chat.Status.Asking", "The agent waits for your answer.");
    }

    if (chat_.IsRetrying()) {
        return Loc("EditorAgent.Chat.Status.Retrying", "No answer from the model. Trying again…");
    }

    if (chat_.IsWaiting()) {
        return Loc("EditorAgent.Chat.Status.Working", "Working…");
    }

    const AgentChatTokens& tokens = chat_.LastTokens();
    if (tokens.read == 0 && tokens.written == 0) {
        return Text();
    }

    return Text::Format(
        Loc("EditorAgent.Chat.Status.Tokens",
            "Last answer: {Read, number} tokens read ({Cached, number} from cache), {Written, "
            "number} written"),
        {{"Read", tokens.read}, {"Cached", tokens.cached}, {"Written", tokens.written}});
}

bool AgentChatPanel::NeedsRefresh() const noexcept {
    return stack_ && (shownRevision_ != chat_.Revision() || shownAgents_ != agents_.Revision());
}

void AgentChatPanel::Refresh() noexcept {
    if (!NeedsRefresh()) {
        return;
    }

    shownRevision_ = chat_.Revision();
    Result<void> shown = ShowAgents();
    if (shown) {
        shown = ShowRows();
    }

    if (shown) {
        shown = ShowRequest();
    }

    if (shown) {
        shown =
            ui::BindPlainLabel(*status_, shaper_, ui::BlankIfEmpty(StatusOf()), ui::SmallFontSize);
    }

    if (shown) {
        shown = send_->SetText(chat_.IsWaiting() ? StopText : SendText);
    }

    if (!shown) {
        Log::Warning(LogEditorAgent, "The chat could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    hint_->SetVisibility(rows_.IsEmpty() ? ui::Visibility::HitTestInvisible
                                         : ui::Visibility::Collapsed);
    if (follow_) {
        scroll_->ScrollToEnd();
    }
}

void AgentChatPanel::PressSend() noexcept {
    if (chat_.IsWaiting()) {
        chat_.Stop();
        return;
    }

    Submit();
}

void AgentChatPanel::Submit() noexcept {
    ui::EditableText& editor = input_->Editor();
    // 조합 중인 글자를 빼고 보내면 말이 잘린다.
    editor.CommitComposition();
    if (chat_.Send(editor.GetText())) {
        follow_ = true;
        if (auto cleared = editor.SetText({}); !cleared) {
            Log::Warning(LogEditorAgent, "The message box could not be cleared ({Error})",
                         ErrorCodeName(cleared.Error()));
        }
    }

    Refresh();
}

ui::KeyReply AgentChatPanel::PreviewKey(const ui::KeyEvent& key) noexcept {
    const bool enter =
        key.chord.key == input::Key::Enter || key.chord.key == input::Key::NumpadEnter;
    if (key.input.type != input::InputEventType::KeyDown || !enter || key.chord.shift) {
        return ui::KeyReply::Unhandled();
    }

    if (!key.input.repeat) {
        Submit();
    }

    return ui::KeyReply::Handled();
}

void AgentChatPanel::OnScrolled(float offset) noexcept {
    follow_ = scroll_->GetMaxScrollOffset() - offset <= ChatFollowDistance;
}

StringView AgentChatPanel::StatusText() const noexcept {
    return status_ ? status_->GetText() : StringView();
}

Vec2 AgentChatPanel::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AgentChatPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged = stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    // 줄바꿈으로 답의 높이가 한 배치 늦게 정해지면 끝도 다시 맞춘다.
    if (arranged && follow_ && scroll_->GetScrollOffset() < scroll_->GetMaxScrollOffset()) {
        scroll_->ScrollToEnd();
    }

    return arranged;
}

} // namespace rocks::editor
