#include "ProjectRebuildWindow.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Localization/Loc.h>
#include <Platform/Process.h>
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
                                           const ShellProjectRebuild& input) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), input_(input), rebuild_(process_) {
    if (input_.executablePath.IsEmpty()) {
        Log::Info(LogEditorFramework,
                  "Project rebuild is off: the shell was given no executable path");
        return;
    }

    if (auto found = FindSdkBuildTool(input_.executablePath, tool_); !found) {
        Log::Info(LogEditorFramework,
                  "Project rebuild is off: no SDK build tool was found above {Path} ({Error})",
                  input_.executablePath, ErrorCodeName(found.Error()));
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

    const ProjectRebuildRequest request{.tool = tool_.Tool(),
                                        .sdkRoot = tool_.SdkRoot(),
                                        .projectDirectory = input_.projectDirectory,
                                        .projectName = input_.projectName,
                                        .configuration = input_.configuration};
    if (auto started = rebuild_.Start(request); !started) {
        // 까닭은 ProjectRebuild가 Error로 남겼다.
        SetStatusLine(
            ProjectRebuildFailedText.Format({{"Reason", Text::FromValue(rebuild_.FailureText())}}));
        return;
    }

    SetPhase(ProjectRebuildPhase::Building);
    SetStatusLine(ProjectRebuildBuildingText.Format(
        {{"Project", Text::FromValue(input_.projectName)},
         {"Configuration", Text::FromValue(input_.configuration)}}));
}

void ProjectRebuildWindow::CancelRebuild() noexcept {
    if (phase_ == ProjectRebuildPhase::Building) {
        rebuild_.Cancel();
    }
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
        rebuild_.Cancel();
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
    Array<platform::ProcessArgument> arguments(allocator_);
    platform::FileStatus status{};
    if (!arguments.TryReserve(input_.arguments.Size())) {
        status = {.code = platform::FileCode::OutOfMemory, .nativeError = 0};
    }

    for (const StringView argument : input_.arguments) {
        if (!status) {
            break;
        }

        (void)arguments.TryPushBack({.text = argument.Data(), .bytes = argument.ByteCount()});
    }

    platform::DetachedProcess launched;
    if (status) {
        const platform::ProcessStartInfo info{
            .executable = input_.executablePath.Data(),
            .executableBytes = input_.executablePath.ByteCount(),
            .arguments = arguments.Data(),
            .argumentCount = arguments.Size(),
            .workingDirectory = nullptr,
            .workingDirectoryBytes = 0,
            .input = platform::ProcessStreamMode::Null,
            .output = platform::ProcessStreamMode::Null,
            .error = platform::ProcessStreamMode::Null,
            .mergeErrorIntoOutput = false,
            .priority = platform::ProcessPriority::Normal,
        };
        status = platform::LaunchDetachedProcess(info, launched);
    }

    if (!status) {
        const ErrorCode error = FileErrorCode(status);
        Log::Error(LogEditorFramework,
                   "Rocks Strata could not be restarted after the rebuild ({Error}, OS error "
                   "{Native})",
                   ErrorCodeName(error), status.nativeError);
        SetPhase(ProjectRebuildPhase::RelaunchFailed);
        SetStatusLine(ProjectRebuildRelaunchFailedText.Format(
            {{"Error", Text::FromValue(ErrorCodeName(error))}}));
        return;
    }

    if (launched.boundToParentJob) {
        Log::Warning(LogEditorFramework,
                     "The restarted Rocks Strata (process {Id}) stays in this process's job; it "
                     "ends when the job owner closes it",
                     launched.processId);
    }

    Log::Info(LogEditorFramework, "Restarted Rocks Strata as process {Id}; closing this shell",
              launched.processId);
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
