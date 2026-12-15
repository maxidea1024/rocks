#include "ProjectRebuildWindow.h"

#include "ShellRelaunch.h"
#include "ShellSparksSave.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWindowHost/Window/UiWindow.h>

namespace rocks::editor {

namespace {

// 본문 줄 사이 간격이다: 까닭 위, 목록 머리 위, 진행 줄 위(UE 대화상자 문단 간격과 비슷하게).
constexpr float ReasonGap = 6.0f;
constexpr float SectionGap = 12.0f;
constexpr float ModuleGap = 2.0f;

void BindLine(ui::TextLabel& label, const SharedPtr<ui::TextShaper>& shaper,
              const Text& text) noexcept {
    if (auto bound = ui::BindPlainLabel(label, shaper, ui::BlankIfEmpty(text), ui::NormalFontSize);
        !bound) {
        Log::Warning(LogEditorFramework,
                     "A project rebuild window text could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

} // namespace

ProjectRebuildWindow::ProjectRebuildWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                           const ShellProjectRebuild& input,
                                           StringView executablePath,
                                           Span<const StringView> launchArguments) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), input_(input), executablePath_(executablePath),
      launchArguments_(launchArguments), rebuild_(process_) {
    if (executablePath_.IsEmpty()) {
        Log::Info(LogEditorFramework,
                  "Project rebuild is off: the shell was given no executable path");
        return;
    }

    if (auto found = FindSdkBuildTool(executablePath_, tool_); !found) {
        Log::Info(LogEditorFramework,
                  "Project rebuild is off: no SDK build tool was found above {Path} ({Error})",
                  executablePath_, ErrorCodeName(found.Error()));
        return;
    }

    toolAvailable_ = true;
}

ProjectRebuildWindow::~ProjectRebuildWindow() noexcept {
    // 셸이 끝날 때 돌던 빌드는 PlatformProjectBuildProcess 소멸이 끝낸다(자손 포함).
    if (rebuild_.State() == ProjectRebuildState::Running) {
        Log::Warning(LogEditorFramework, "The project rebuild is stopped because the shell closes");
    }
}

void ProjectRebuildWindow::Attach(ui::Element& anchor, ui::UiWindow& primary,
                                  ui::TextLabel* statusText) noexcept {
    anchor_ = &anchor;
    primary_ = &primary;
    statusText_ = statusText;
}

void ProjectRebuildWindow::Tick() noexcept {
    if (!opened_ && anchor_ != nullptr) {
        if (auto shown = Open(); !shown) {
            Log::Error(LogEditorFramework,
                       "The project rebuild window could not be opened ({Error}); continuing with "
                       "engine modules only",
                       ErrorCodeName(shown.Error()));
        }
    }

    // 저장 compile 도구가 끝났으면 빌드 도구를 시작한다(b-D7 — 셸 프레임이 저장 compile Tick을 먼저
    // 부른다).
    if (waitingForCompile_ && sparksSave_ != nullptr && sparksSave_->IsToolIdle()) {
        waitingForCompile_ = false;
        LaunchTool();
    }

    if (phase_ != ProjectRebuildPhase::Building) {
        // 창 X로 취소한 빌드는 창 없이 끝까지 회수한다.
        if (rebuild_.State() == ProjectRebuildState::Running) {
            rebuild_.Pump(*this);
        }

        return;
    }

    lineChanged_ = false;
    rebuild_.Pump(*this);
    if (lineChanged_ && phase_ == ProjectRebuildPhase::Building && rebuild_.LastLineCount() != 0) {
        SetStatusLine(Text::FromValue(rebuild_.LastLine(rebuild_.LastLineCount() - 1)));
    }
}

Result<void> ProjectRebuildWindow::Open() noexcept {
    if (opened_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    opened_ = true;
    if (anchor_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto content = BuildContent();
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ProjectRebuildWindow* self = this;
    ui::CustomDialogButton buttons[] = {
        {.text = ProjectRebuildRebuildText,
         .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->StartRebuild(); }),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = ProjectRebuildOpenWithoutText,
         .onClicked =
             Delegate<void()>::CreateLambda([self]() noexcept { self->ContinueWithoutModules(); })},
        {.text = ProjectRebuildQuitText,
         .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->Quit(); })},
        {.text = ProjectRebuildCancelText,
         .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->CancelRebuild(); }),
         .role = ui::CustomDialogButtonRole::Cancel}};
    Result<void> shown = dialog.Value()->Initialize(
        {.title = ProjectRebuildTitleText,
         .content = content.Value(),
         .buttons = buttons,
         // 목록은 최대 16줄이라 스크롤 없이 모두 보인다(아래 진행·까닭 줄이 가려지지 않게).
         .useScrollBox = false,
         .autoCloseOnButtonPress = false});
    if (shown) {
        dialog_ = dialog.Value();
        SetPhase(ProjectRebuildPhase::Prompt);
        shown = dialog_->Show(*anchor_,
                              ui::CustomDialog::ClosedCallback::CreateLambda(
                                  [self](int32 result) noexcept { self->HandleClosed(result); }));
    }

    if (!shown) {
        dialog_.Reset();
        return shown;
    }

    Log::Info(LogEditorFramework, "The project rebuild window is open for {Project}",
              input_.projectName);
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> ProjectRebuildWindow::BuildContent() noexcept {
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<SharedPtr<ui::Element>>::Failure(column.Error());
    }

    ui::VerticalStack& stack = *column.Value();
    Result<SharedPtr<ui::TextLabel>> added = AddLine(
        stack, ProjectRebuildMessageText.Format({{"Project", Text::FromValue(input_.projectName)}}),
        false, 0.0f);
    if (added) {
        added = AddLine(stack, Text::FromValue(input_.reason), true, ReasonGap);
    }

    const usize total = input_.expectedModules.Size();
    if (added && total != 0) {
        added = AddLine(stack, ProjectRebuildModulesText, false, SectionGap);
    }

    const usize shown = ProjectRebuildPrompt::ShownModuleCount(total);
    for (usize index = 0; added && index < shown; ++index) {
        added = AddLine(stack, Text::FromValue(input_.expectedModules[index]), false, ModuleGap);
        moduleLineCount_ += added ? 1 : 0;
    }

    const usize more = ProjectRebuildPrompt::MoreModuleCount(total);
    if (added && more != 0) {
        added = AddLine(stack,
                        ProjectRebuildMoreModulesText.Format({{"Count", static_cast<int64>(more)}}),
                        true, ModuleGap);
        hasMoreLine_ = static_cast<bool>(added);
    }

    if (added) {
        added = AddLine(stack, toolAvailable_ ? Text{} : Text(ProjectRebuildToolMissingText), true,
                        SectionGap);
    }

    if (!added) {
        return Result<SharedPtr<ui::Element>>::Failure(added.Error());
    }

    statusLine_ = added.Value();
    return Result<SharedPtr<ui::Element>>::Success(column.Value());
}

Result<SharedPtr<ui::TextLabel>> ProjectRebuildWindow::AddLine(ui::VerticalStack& column,
                                                               const Text& text, bool subdued,
                                                               float gapBefore) noexcept {
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(text), ui::NormalFontSize);
    if (!label) {
        return label;
    }

    if (subdued) {
        label.Value()->SetColor(ui::ColorRef{.source = ui::ColorSource::SubduedForeground,
                                             .slot = ui::ThemeSlot::White,
                                             .value = LinearColor{1, 1, 1, 1}});
    }

    Result<void> built =
        label.Value()->SetLayoutOptions(WrapWidth, text::TextAlignment::Left, true);
    if (built) {
        ui::StackSlot slot = ui::Auto;
        slot.before = gapBefore;
        built = column.TryAddSlot(label.Value(), slot);
    }

    if (!built) {
        return Result<SharedPtr<ui::TextLabel>>::Failure(built.Error());
    }

    return label;
}

void ProjectRebuildWindow::StartRebuild() noexcept {
    if (phase_ != ProjectRebuildPhase::Prompt || !toolAvailable_) {
        return;
    }

    // 한 번에 도구 하나다: 돌던 저장 compile은 취소하고 끝난 것을 본 뒤 시작한다(b-D7).
    if (sparksSave_ != nullptr) {
        sparksSave_->HoldForRebuild();
        if (!sparksSave_->IsToolIdle()) {
            waitingForCompile_ = true;
            SetPhase(ProjectRebuildPhase::Building);
            SetStatusLine(ProjectRebuildWaitingText);
            return;
        }
    }

    LaunchTool();
}

void ProjectRebuildWindow::LaunchTool() noexcept {
    const ProjectRebuildRequest request{.tool = tool_.Tool(),
                                        .sdkRoot = tool_.SdkRoot(),
                                        .projectDirectory = input_.projectDirectory,
                                        .projectName = input_.projectName,
                                        .configuration = input_.configuration};
    if (auto started = rebuild_.Start(request); !started) {
        // 까닭은 ProjectRebuild가 Error로 남겼다.
        ReleaseSparksSave();
        SetPhase(ProjectRebuildPhase::Prompt);
        SetStatusLine(
            ProjectRebuildFailedText.Format({{"Reason", Text::FromValue(rebuild_.FailureText())}}));
        return;
    }

    SetPhase(ProjectRebuildPhase::Building);
    SetStatusLine(ProjectRebuildBuildingText.Format(
        {{"Project", Text::FromValue(input_.projectName)},
         {"Configuration", Text::FromValue(input_.configuration)}}));
}

void ProjectRebuildWindow::ReleaseSparksSave() noexcept {
    waitingForCompile_ = false;
    if (sparksSave_ != nullptr) {
        sparksSave_->ReleaseRebuild();
    }
}

void ProjectRebuildWindow::CancelRebuild() noexcept {
    if (phase_ != ProjectRebuildPhase::Building) {
        return;
    }

    // 아직 빌드 도구를 시작하지 않았다(저장 compile을 기다리는 중).
    if (waitingForCompile_) {
        ReleaseSparksSave();
        SetPhase(ProjectRebuildPhase::Prompt);
        SetStatusLine(ProjectRebuildCancelledText);
        return;
    }

    rebuild_.Cancel();
}

void ProjectRebuildWindow::ContinueWithoutModules() noexcept {
    if (dialog_ && dialog_->IsOpen()) {
        closingByChoice_ = true;
        (void)dialog_->Close();
        closingByChoice_ = false;
    }

    Log::Info(LogEditorFramework, "Continuing without the game modules of {Project}",
              input_.projectName);
    if (statusText_ != nullptr) {
        if (auto bound =
                statusText_->BindText(ProjectRebuildNotLoadedText, shaper_, ui::FontStyle{});
            !bound) {
            Log::Warning(LogEditorFramework,
                         "The status bar could not show that game modules are not loaded ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }
}

void ProjectRebuildWindow::Dismiss() noexcept {
    if (dialog_ && dialog_->IsOpen() && phase_ == ProjectRebuildPhase::Prompt) {
        ContinueWithoutModules();
    }
}

void ProjectRebuildWindow::Quit() noexcept {
    exitCode_ = ShellProjectModulesIncompatibleExitCode;
    Log::Info(LogEditorFramework, "Quitting because the game modules of {Project} are not loaded",
              input_.projectName);
    RequestShellClose();
}

void ProjectRebuildWindow::HandleClosed(int32) noexcept {
    if (closingByChoice_) {
        return;
    }

    // 창 X·Escape·호스트가 창을 뺀 경우다.
    switch (phase_) {
    case ProjectRebuildPhase::Building:
        Log::Info(LogEditorFramework,
                  "The project rebuild window was closed; cancelling the build");
        if (waitingForCompile_) {
            ReleaseSparksSave();
        } else {
            rebuild_.Cancel();
        }

        phase_ = ProjectRebuildPhase::Prompt;
        ContinueWithoutModules();
        break;
    case ProjectRebuildPhase::RelaunchFailed:
        Quit();
        break;
    case ProjectRebuildPhase::Relaunching:
        break;
    case ProjectRebuildPhase::Prompt:
        ContinueWithoutModules();
        break;
    }
}

void ProjectRebuildWindow::OnOutputLine(StringView, bool) noexcept {
    lineChanged_ = true;
}

void ProjectRebuildWindow::OnFinished(const ProjectRebuild& rebuild) noexcept {
    // 빌드 도구가 끝났다 — 저장 compile을 놓는다(남은 표시는 다음 Tick이 compile한다, b-D7).
    ReleaseSparksSave();
    // 창을 닫아 취소한 빌드다(창이 없다).
    if (phase_ != ProjectRebuildPhase::Building) {
        return;
    }

    switch (rebuild.State()) {
    case ProjectRebuildState::Succeeded:
        Relaunch();
        return;
    case ProjectRebuildState::Cancelled:
        SetPhase(ProjectRebuildPhase::Prompt);
        SetStatusLine(ProjectRebuildCancelledText);
        return;
    default:
        SetPhase(ProjectRebuildPhase::Prompt);
        SetStatusLine(
            ProjectRebuildFailedText.Format({{"Reason", Text::FromValue(rebuild.FailureText())}}));
        return;
    }
}

void ProjectRebuildWindow::Relaunch() noexcept {
    // 실패 원인(OS 오류 번호)은 RelaunchStrata가 남긴다.
    auto launched = RelaunchStrata(allocator_, executablePath_, launchArguments_);
    if (!launched) {
        SetPhase(ProjectRebuildPhase::RelaunchFailed);
        SetStatusLine(ProjectRebuildRelaunchFailedText.Format(
            {{"Error", Text::FromValue(ErrorCodeName(launched.Error()))}}));
        return;
    }

    Log::Info(LogEditorFramework, "Restarted Rocks Strata as process {Id}; closing this shell",
              launched.Value());
    SetPhase(ProjectRebuildPhase::Relaunching);
    SetStatusLine(ProjectRebuildRelaunchingText);
    RequestShellClose();
}

void ProjectRebuildWindow::RequestShellClose() noexcept {
    if (primary_ == nullptr) {
        Log::Error(LogEditorFramework, "The shell cannot close: no main window is attached");
        return;
    }

    // 모달이 열린 동안 막힌 창(주 창 포함)의 닫기 요청은 창 묶음이 지운다(41.3절). 그래서 창을 먼저
    // 닫고 셸 닫기를 요청한다. 닫힘 콜백이 이 선택을 X 닫기로 오해하지 않게 표시를 세운다.
    if (dialog_ && dialog_->IsOpen()) {
        closingByChoice_ = true;
        (void)dialog_->Close();
        closingByChoice_ = false;
    }

    primary_->NativeWindow().RequestClose();
}

void ProjectRebuildWindow::SetPhase(ProjectRebuildPhase phase) noexcept {
    phase_ = phase;
    if (!dialog_) {
        return;
    }

    const ProjectRebuildButtons states = Buttons();
    const ProjectRebuildButtonState ordered[] = {states.rebuild, states.openWithout, states.quit,
                                                 states.cancel};
    for (usize index = 0; index < dialog_->ButtonCount(); ++index) {
        ui::Button* button = dialog_->ButtonAt(index);
        button->SetVisibility(ordered[index].visible ? ui::Visibility::Visible
                                                     : ui::Visibility::Collapsed);
        (void)dialog_->SetButtonEnabled(index, ordered[index].enabled);
    }
}

void ProjectRebuildWindow::SetStatusLine(const Text& text) noexcept {
    if (statusLine_) {
        BindLine(*statusLine_, shaper_, text);
    }
}

} // namespace rocks::editor
