#include "ShellProjectSwitch.h"

#include "../Projects/RecentProjects.h"
#include "ShellLevels.h"
#include "ShellRelaunch.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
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

} // namespace

ShellProjectSwitch::ShellProjectSwitch(Allocator& allocator, ShellLevels& levels,
                                       EditorNotifications& notifications,
                                       StringView executablePath,
                                       Span<const StringView> launchArguments,
                                       StringView currentDescriptor) noexcept
    : allocator_(allocator), levels_(levels), notifications_(notifications),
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
        Notify(path, ErrorCode::Unsupported);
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
        Notify(path, ErrorCode::NotFound);
        return;
    }

    if (auto assigned = pending_.TryAssign(path); !assigned) {
        Log::Error(LogEditorFramework, "Out of memory while switching to the project {Path}", path);
        return;
    }

    // 바뀐 레벨을 묻는다. 답(Save 성공·Don't Save) 뒤에 띄운다. 취소하면 아무것도 띄우지 않는다.
    ShellProjectSwitch* self = this;
    levels_.ConfirmDiscard(
        ShellLevels::Continuation::CreateLambda([self]() noexcept { self->Launch(); }));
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
        Notify(path, built.Error());
        pending_.Clear();
        return;
    }

    auto launched = RelaunchStrata(allocator_, executablePath_, arguments.View());
    if (!launched) {
        Notify(path, launched.Error());
        pending_.Clear();
        return;
    }

    Log::Info(LogEditorFramework,
              "Restarted Rocks Strata with the project {Path} as process {Id}; closing this shell",
              path, launched.Value());
    pending_.Clear();
    // 묻기는 끝났다. 닫기 guard가 다시 묻지 않게 확인 표지를 켠다.
    levels_.ConfirmExit();
    if (primary_ == nullptr) {
        Log::Error(LogEditorFramework, "The shell cannot close: no main window is attached");
        return;
    }

    primary_->NativeWindow().RequestClose();
}

void ShellProjectSwitch::Notify(StringView path, ErrorCode error) noexcept {
    ui::NotificationInfo info(allocator_);
    if (error == ErrorCode::NotFound) {
        info.text = Text(SwitchMissingText);
    } else if (error == ErrorCode::Unsupported) {
        info.text = Text(SwitchOffText);
    } else {
        info.text = Text(SwitchFailedText);
    }

    info.subText = Text::FromValue(path);
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = ProjectSwitchFailureExpire;
    (void)notifications_.AddShowLogLink(info);
    auto added = notifications_.Add(Move(info));
    if (!added && added.Error() != ErrorCode::NotReady) {
        Log::Warning(LogEditorFramework,
                     "The project switch failure notification could not be shown ({Error})",
                     ErrorCodeName(added.Error()));
    }
}

} // namespace rocks::editor
