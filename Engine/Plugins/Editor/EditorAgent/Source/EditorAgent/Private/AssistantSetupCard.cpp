#include "AssistantSetupCard.h"

#include "AgentChatCommand.h"
#include "AgentChatPath.h"
#include "AgentChatProgram.h"
#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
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

constexpr Vec4 CardPadding{14, 12, 14, 12};
constexpr float CardGap = 9.0f;
constexpr Vec2 ButtonGap{6, 6};
constexpr float DetailRadius = 6.0f;
constexpr Vec4 DetailPadding{8, 6, 8, 6};

Text Title(const AssistantSetupCard::Shown& shown) noexcept {
    const Text agent = Text::FromValue(shown.agent);
    if (shown.problem == AgentChatProblem::NotAllowed) {
        return Text::Format(Loc("EditorAgent.Setup.Allow", "Allow {Agent} to run?"),
                            {{"Agent", agent}});
    }

    if (shown.problem == AgentChatProblem::NotInstalled) {
        return Text::Format(Loc("EditorAgent.Setup.Install", "{Agent} is not installed"),
                            {{"Agent", agent}});
    }

    return shown.problem != AgentChatProblem::None
               ? Text::Format(Loc("EditorAgent.Setup.CannotStart", "{Agent} cannot start"),
                              {{"Agent", agent}})
               : Text(Loc("EditorAgent.Setup.ReadOnly", "This chat is read-only"));
}

bool IsAddress(StringView text) noexcept {
    return text.StartsWith("https://");
}

} // namespace

AssistantSetupCard::AssistantSetupCard(Allocator& allocator, AssistantParts& parts,
                                       AssistantActions& actions, Buttons&& buttons) noexcept
    : Frame(allocator), parts_(parts), actions_(actions), buttons_(Move(buttons)),
      agent_(allocator), detail_(allocator) {
}

AssistantSetupCard::~AssistantSetupCard() noexcept = default;

Result<void> AssistantSetupCard::Build() noexcept {
    content_ = parts_.Column(CardGap);
    if (parts_.IsGood()) {
        parts_.Check(SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, AssistantStyle::CardRadius,
                                       ui::ThemeSlot::Warning, AssistantStyle::Outline)));
        parts_.Check(SetPadding(CardPadding));
        parts_.Check(TryAddChild(content_));
        SetVisibility(ui::Visibility::Collapsed);
    }

    return parts_.Take();
}

Result<void> AssistantSetupCard::Refresh(const Shown& shown) noexcept {
    if (shown.problem == problem_ && shown.access == access_ && shown.agent == agent_.View() &&
        shown.detail == detail_.View()) {
        return Result<void>::Success();
    }

    problem_ = shown.problem;
    access_ = shown.access;
    parts_.Check(agent_.TryAssign(shown.agent));
    parts_.Check(detail_.TryAssign(shown.detail));
    while (content_->ChildCount() > 0) {
        content_->RemoveSlot(*content_->ChildAt(content_->ChildCount() - 1));
    }

    const bool shows =
        shown.problem != AgentChatProblem::None || shown.access != AgentChatAccess::Open;
    if (shows) {
        Fill(shown);
    }

    SetVisibility(shows ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    return parts_.Take();
}

void AssistantSetupCard::AddPlaces(StringView command) noexcept {
    Allocator& allocator = parts_.GetAllocator();
    if (!command.IsEmpty()) {
        String program(allocator);
        // 빈 명령줄처럼 읽지 못하면 말할 것이 없다.
        if (!ReadAgentProgramName(command, program)) {
            return;
        }

        const Text name = Text::FromValue(program.View());
        parts_.Add(content_,
                   parts_.Paragraph(
                       IsAgentPathAbsolute(program.View())
                           ? Text::Format(Loc("EditorAgent.Setup.LookedAt",
                                              "There is no program at {Program}."),
                                          {{"Program", name}})
                           : Text::Format(Loc("EditorAgent.Setup.LookedInPath",
                                              "{Program} was not found in the folders of the PATH "
                                              "variable."),
                                          {{"Program", name}}),
                       AssistantStyle::Small(), AssistantStyle::Dim()));
        return;
    }

    AgentChatProgramPlaces places(allocator);
    StringBuilder<512> list(allocator);
    if (!parts_.Check(places.ReadFromSystem())) {
        return;
    }

    WriteClaudeCodePlaces(places, list);
    if (!parts_.Check(list.Status())) {
        return;
    }

    parts_.Add(content_,
               parts_.Paragraph(Loc("EditorAgent.Setup.LookedInPlaces",
                                    "It was not found in the folders of the PATH variable or in "
                                    "these places:"),
                                AssistantStyle::Small(), AssistantStyle::Dim()));
    parts_.Add(content_,
               parts_.Selectable(list.View(), AssistantStyle::Mono(), AssistantStyle::Dim()));
}

void AssistantSetupCard::Fill(const Shown& shown) noexcept {
    const bool allows = shown.problem == AgentChatProblem::NotAllowed;
    const bool installs = shown.problem == AgentChatProblem::NotInstalled;
    const Text title = Title(shown);
    auto head = parts_.Row(CardGap);
    auto titleText = parts_.Paragraph(title, AssistantStyle::Strong(),
                                      ui::ColorRef{ui::ColorSource::Foreground});
    parts_.AddBeside(head,
                     parts_.Icon(allows ? assistant_icons::Mode : ui::icons::Info,
                                 AssistantStyle::IconSize,
                                 AssistantStyle::Slot(ui::ThemeSlot::Warning)),
                     AssistantStyle::IconSize, titleText);
    parts_.Add(head, titleText, ui::Fill(1));
    parts_.Add(content_, head);
    const Text why = shown.problem != AgentChatProblem::None
                         ? AssistantText::Problem(shown.problem)
                         : AssistantText::Access(shown.access, shown.agent);
    parts_.Add(content_, parts_.Paragraph(why, AssistantStyle::Body(), AssistantStyle::Dim()));
    if (allows) {
        parts_.Add(content_,
                   parts_.Paragraph(
                       Loc("EditorAgent.Setup.AllowNote",
                           "It runs with your permissions and can use the network. What it may "
                           "change without asking is up to the mode below."),
                       AssistantStyle::Body(), AssistantStyle::Dim()));
        // 직접 넣은 명령의 에이전트는 프로젝트 폴더의 설정을 읽는다.
        if (!shown.command.IsEmpty()) {
            parts_.Add(content_,
                       parts_.Paragraph(
                           Loc("EditorAgent.Setup.ReadsProject",
                               "This agent reads the settings in the project folder and can run "
                               "the commands written there. Allow it only for projects you trust."),
                           AssistantStyle::Body(), AssistantStyle::Slot(ui::ThemeSlot::Warning)));
        }
    }

    if ((allows || installs) && !shown.detail.IsEmpty()) {
        parts_.Add(content_,
                   parts_.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, DetailRadius),
                              DetailPadding,
                              parts_.Selectable(shown.detail, AssistantStyle::Mono(),
                                                ui::ColorRef{ui::ColorSource::Foreground})));
    }

    if (installs) {
        AddPlaces(shown.command);
    }

    if (allows && !shown.folder.IsEmpty()) {
        StringBuilder<256> path(parts_.GetAllocator());
        AppendAgentWrappedPath(path, shown.folder);
        parts_.Check(path.Status());
        parts_.Add(content_,
                   parts_.Paragraph(
                       Text::Format(Loc("EditorAgent.Setup.Folder", "Project folder: {Folder}"),
                                    {{"Folder", Text::FromValue(path.View())}}),
                       AssistantStyle::Small(), AssistantStyle::Dim()));
    }

    auto buttons = parts_.Make<ui::WrapStack>();
    if (!buttons) {
        return;
    }

    buttons->SetUseAllottedSize(true);
    parts_.Check(buttons->SetSpacing(ButtonGap));
    const auto offer = [&](const Text& name, bool primary, Delegate<void()>&& run) noexcept {
        if (auto button = parts_.TextButton(name, primary, Move(run)); button) {
            parts_.Check(buttons->TryAddSlot(button, {}));
        }
    };
    if (allows) {
        offer(Loc("EditorAgent.Setup.AllowButton", "Allow in this project"), true,
              Delegate<void()>::CreateLambda([this]() noexcept { buttons_.allow.Execute(); }));
    }

    if (installs && !shown.detail.IsEmpty()) {
        const bool address = IsAddress(shown.detail);
        offer(address ? Text(Loc("EditorAgent.Setup.OpenSite", "Open the site"))
                      : Text(Loc("EditorAgent.Setup.CopyCommand", "Copy command")),
              false, Delegate<void()>::CreateLambda([this, address]() noexcept {
                  if (address) {
                      actions_.OpenLink(detail_.View());
                  } else {
                      actions_.Copy(detail_.View());
                  }
              }));
    }

    if (shown.problem != AgentChatProblem::None && !allows) {
        offer(Loc("EditorAgent.Setup.Check", "Check Again"), false,
              Delegate<void()>::CreateLambda([this]() noexcept { buttons_.check.Execute(); }));
        if (!installs) {
            offer(Loc("EditorAgent.Setup.Log", "Output Log"), false,
                  Delegate<void()>::CreateLambda([this]() noexcept { actions_.OpenLog(); }));
        }
    }

    if (shown.problem == AgentChatProblem::None && shown.access == AgentChatAccess::OtherEditor) {
        offer(Loc("EditorAgent.Setup.Check", "Check Again"), false,
              Delegate<void()>::CreateLambda([this]() noexcept { buttons_.takeOver.Execute(); }));
    }

    if (shown.problem == AgentChatProblem::None && shown.access == AgentChatAccess::OtherAgent) {
        offer(Text::Format(Loc("EditorAgent.Setup.Adopt", "Continue with {Agent}"),
                           {{"Agent", Text::FromValue(shown.chosen)}}),
              true,
              Delegate<void()>::CreateLambda([this]() noexcept { buttons_.adopt.Execute(); }));
    }

    if (shown.problem != AgentChatProblem::None) {
        offer(Loc("EditorAgent.Setup.Settings", "Agent Settings"), false,
              Delegate<void()>::CreateLambda([this]() noexcept { actions_.OpenSettings(); }));
    }

    if (buttons->ChildCount() > 0) {
        parts_.Add(content_, buttons);
    }

    parts_.Name(content_, title);
}

} // namespace rocks::editor
