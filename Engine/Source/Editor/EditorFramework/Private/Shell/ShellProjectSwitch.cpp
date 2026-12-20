#include "ShellProjectSwitch.h"

#include "../Projects/RecentProjects.h"
#include "ShellExitPrompts.h"
#include "ShellRelaunch.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <PlatformWindow/Window.h>
#include <Projects/ProjectLocation.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiWindowHost/Window/UiWindow.h>

namespace rocks::editor {

namespace {

// 작업 폴더 경로를 받을 칸 크기다(OS 경로 상한보다 넉넉하게).
constexpr usize SwitchWorkingDirectoryBytes = 4096;

constexpr TextLiteral SwitchMissingText =
    Loc("Shell.Projects.SwitchMissing", "The project file no longer exists");
constexpr TextLiteral SwitchFailedText =
    Loc("Shell.Projects.SwitchFailed", "Rocks Strata could not be restarted with the project");
constexpr TextLiteral SwitchOffText =
    Loc("Shell.Projects.SwitchOff", "Rocks Strata cannot restart itself in this run");
constexpr TextLiteral RestartFailedText =
    Loc("Shell.Restart.Failed", "Rocks Strata could not be restarted");
constexpr TextLiteral SwitchDialogFailedText =
    Loc("Shell.Projects.DialogFailed", "The project file dialog could not be shown");
constexpr TextLiteral BrowseTitleText = Loc("Shell.Projects.BrowseTitle", "Open Project");
constexpr TextLiteral BrowseFilterText = Loc("Shell.Projects.BrowseFilter", "Rocks Project");

// 대화상자에 넘길 글을 푼다. 풀지 못하면 원문 패턴이다(원인은 Warning — 조용히 넘기지 않는다).
Result<void> ResolveSwitchText(const TextLiteral& literal, const TextContextSnapshot& texts,
                               String& out) noexcept {
    const Text text(literal);
    auto shown = ResolveText(text, texts);
    if (!shown) {
        Log::Warning(LogEditorFramework, "A project dialog text could not be resolved ({Error})",
                     ErrorCodeName(shown.Error()));
        return out.TryAssign(text.SourcePattern());
    }

    return out.TryAssign(shown.Value().value.View());
}

} // namespace

ShellProjectSwitch::ShellProjectSwitch(Allocator& allocator, ShellExitPrompts* exits,
                                       EditorNotifications& notifications,
                                       StringView executablePath,
                                       Span<const StringView> launchArguments,
                                       StringView currentDescriptor) noexcept
    : allocator_(allocator), exits_(exits), notifications_(notifications),
      executablePath_(executablePath), launchArguments_(launchArguments),
      currentDescriptor_(currentDescriptor), pending_(allocator) {
}

void ShellProjectSwitch::AttachWindow(ui::UiWindow& primary) noexcept {
    primary_ = &primary;
}

void ShellProjectSwitch::DetachWindow() noexcept {
    primary_ = nullptr;
    pending_.Clear();
}

bool ShellProjectSwitch::IsCurrent(StringView path) const noexcept {
    return !currentDescriptor_.IsEmpty() && RecentProjects::IsSamePath(currentDescriptor_, path);
}

Result<void> ShellProjectSwitch::MakeDescriptorPath(Allocator& allocator, StringView directory,
                                                    StringView name, String& out) noexcept {
    out.Clear();
    if (directory.IsEmpty() || name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char working[SwitchWorkingDirectoryBytes];
    usize workingBytes = 0;
    const platform::FileStatus status = platform::GetStandardDirectory(
        platform::StandardDirectory::Working, working, sizeof(working), workingBytes);
    if (!status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    auto absolute = Path::MakeAbsolute(allocator, StringView(working, workingBytes), directory);
    if (!absolute) {
        return Result<void>::Failure(absolute.Error());
    }

    auto slashed = Path::NormalizeFilename(allocator, absolute.Value().View());
    if (!slashed) {
        return Result<void>::Failure(slashed.Error());
    }

    Result<void> built = out.TryAppend(slashed.Value().View());
    if (built && !slashed.Value().View().EndsWith("/")) {
        built = out.TryAppend("/");
    }

    if (built) {
        built = out.TryAppend(name);
    }

    if (built) {
        built = out.TryAppend(ProjectDescriptorExtension);
    }

    if (!built) {
        out.Clear();
    }

    return built;
}

void ShellProjectSwitch::SwitchTo(StringView path) noexcept {
    if (!CanSwitch()) {
        Log::Warning(LogEditorFramework,
                     "Rocks Strata cannot switch to {Path}: it was started without its "
                     "executable path",
                     path);
        Notify(SwitchOffText, path);
        return;
    }

    if (IsCurrent(path)) {
        Log::Info(LogEditorFramework, "The project {Path} is already open", path);
        return;
    }

    bool exists = false;
    const platform::FileStatus status =
        platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
    if (!status || !exists) {
        Log::Warning(LogEditorFramework, "The project {Path} cannot be opened: {Reason}", path,
                     status ? StringView("the file does not exist")
                            : StringView(ErrorCodeName(FileErrorCode(status))));
        Notify(SwitchMissingText, path);
        return;
    }

    if (auto assigned = pending_.TryAssign(path); !assigned) {
        Log::Error(LogEditorFramework, "Out of memory while switching to the project {Path}", path);
        return;
    }

    // 바뀐 레벨·에셋을 묻는다(ShellExitPrompts 사슬). 답 뒤에 띄운다. 취소하면 아무것도 띄우지
    // 않는다.
    ShellProjectSwitch* self = this;
    ConfirmThen(Delegate<void()>::CreateLambda([self]() noexcept { self->Launch(); }));
}

void ShellProjectSwitch::ConfirmThen(Delegate<void()>&& next) noexcept {
    if (exits_ == nullptr) {
        next.ExecuteIfBound();
        return;
    }

    exits_->ConfirmDiscard(Move(next));
}

void ShellProjectSwitch::Browse() noexcept {
    String title(allocator_);
    String filterName(allocator_);
    // OS 대화상자에 보이는 글이라 에디터 UI 언어로 푼다(Localization 8.3절 LZ3f2 — 셸이 준
    // 공급자, 없으면 설치된 기본 공급자, 8.4절 LZ3f3). 호스트는 시작 때 공급자를 설치한다 — 둘 다
    // 없으면 호스트 계약 위반이다.
    const TextContextProvider* provider =
        textProvider_ != nullptr ? textProvider_ : DefaultTextContextProvider();
    if (provider == nullptr) {
        platform::Fatal("The project browse dialog has no installed text context provider");
    }

    const TextContextSnapshot texts = provider->Acquire();
    Result<void> ready = ResolveSwitchText(BrowseTitleText, texts, title);
    if (ready) {
        ready = ResolveSwitchText(BrowseFilterText, texts, filterName);
    }

    Array<String> files(allocator_);
    Result<bool> chosen =
        ready ? Result<bool>::Success(false) : Result<bool>::Failure(ready.Error());
    if (chosen) {
        // 필터 확장자는 점 없이 쓴다(FileDialogFilter 규칙).
        const StringView extensions[] = {
            ProjectDescriptorExtension.SliceBytes(1, ProjectDescriptorExtension.ByteCount() - 1)};
        const desktop_dialogs::FileDialogFilter filters[] = {
            {.name = filterName.View(), .extensions = Span<const StringView>(extensions)}};
        desktop_dialogs::OpenFileDialogArgs args;
        if (primary_ != nullptr) {
            args.parent = primary_->NativeWindow().NativeHandle();
        }

        args.title = title.View();
        args.filters = Span<const desktop_dialogs::FileDialogFilter>(filters);
        chosen = desktop_dialogs::ShowOpenFileDialog(allocator_, args, files);
    }

    if (!chosen) {
        Log::Warning(LogEditorFramework, "The project file dialog could not be shown ({Error})",
                     ErrorCodeName(chosen.Error()));
        Notify(SwitchDialogFailedText, {});
        return;
    }

    if (!chosen.Value() || files.IsEmpty()) {
        return;
    }

    // OS 경로 표기('\\')를 기술자 경로 규칙('/')으로 바꾼다.
    auto path = Path::NormalizeFilename(allocator_, files[0].View());
    if (!path) {
        Log::Warning(LogEditorFramework, "The chosen project path '{Path}' is not usable ({Error})",
                     files[0].View(), ErrorCodeName(path.Error()));
        Notify(SwitchFailedText, files[0].View());
        return;
    }

    SwitchTo(path.Value().View());
}

void ShellProjectSwitch::Launch() noexcept {
    const StringView path = pending_.View();
    if (path.IsEmpty()) {
        return;
    }

    Array<StringView> arguments(allocator_);
    if (auto built = BuildProjectSwitchArguments(launchArguments_, path, arguments); !built) {
        Log::Error(LogEditorFramework,
                   "The arguments for the project {Path} could not be built "
                   "({Error})",
                   path, ErrorCodeName(built.Error()));
        Notify(SwitchFailedText, path);
        pending_.Clear();
        return;
    }

    auto launched = RelaunchStrata(allocator_, executablePath_, arguments.View());
    if (!launched) {
        Notify(SwitchFailedText, path);
        pending_.Clear();
        return;
    }

    Log::Info(LogEditorFramework,
              "Restarted Rocks Strata with the project {Path} as process {Id}; closing this shell",
              path, launched.Value());
    pending_.Clear();
    CloseForRelaunch();
}

Result<void> ShellProjectSwitch::Restart() noexcept {
    if (!CanSwitch()) {
        Log::Warning(LogEditorFramework,
                     "Rocks Strata cannot restart: it was started without its executable path");
        Notify(SwitchOffText, {});
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 바뀐 레벨·에셋을 묻는다(ShellExitPrompts 사슬). 답 뒤에 띄운다. 취소하면 아무것도 띄우지
    // 않는다.
    ShellProjectSwitch* self = this;
    ConfirmThen(Delegate<void()>::CreateLambda([self]() noexcept { self->LaunchRestart(); }));
    return Result<void>::Success();
}

void ShellProjectSwitch::LaunchRestart() noexcept {
    // 같은 인자 그대로다(프로젝트 위치 인자·옵션 모두 — UE RestartEditor).
    auto launched = RelaunchStrata(allocator_, executablePath_, launchArguments_);
    if (!launched) {
        Notify(RestartFailedText, {});
        return;
    }

    Log::Info(LogEditorFramework, "Restarted Rocks Strata as process {Id}; closing this shell",
              launched.Value());
    CloseForRelaunch();
}

void ShellProjectSwitch::CloseForRelaunch() noexcept {
    // 묻기는 끝났다. 닫기 guard가 다시 묻지 않게 확인 표지를 켠다(사슬이 없는 홈 창은 guard도
    // 없다).
    if (exits_ != nullptr) {
        exits_->ConfirmExit();
    }

    if (primary_ == nullptr) {
        Log::Error(LogEditorFramework, "The shell cannot close: no main window is attached");
        return;
    }

    primary_->NativeWindow().RequestClose();
}

void ShellProjectSwitch::Notify(const TextLiteral& text, StringView path) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text(text);
    if (!path.IsEmpty()) {
        info.subText = Text::FromValue(path);
    }

    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = ProjectSwitchFailureExpire;
    // 홈 창은 Output Log가 없어 링크 없이 띄운다(43.4.1절 2).
    if (notifications_.HasShowLog()) {
        (void)notifications_.AddShowLogLink(info);
    }

    // 띄우지 못하면 Add가 원인 Warning을 남긴다(STD93).
    (void)notifications_.Add(Move(info));
}

} // namespace rocks::editor
