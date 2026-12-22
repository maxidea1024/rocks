#include <EditorFramework/Shell/StartupProject.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <EditorShellApi/EditorShell.h>
#include <Projects/AutoLoadProject.h>

namespace rocks::editor {

StartupProject::StartupProject(Allocator& allocator) noexcept
    : file_(allocator), current_(allocator) {
}

Result<void> StartupProject::Open(StringView file) noexcept {
    if (file.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = file_.TryAssign(file); !assigned) {
        return assigned;
    }

    String project(file_.GetAllocator());
    auto exists = ReadAutoLoadProject(file, project);
    state_ = State::File;
    if (exists) {
        mode_ =
            exists.Value() ? StartupProjectMode::MostRecentProject : StartupProjectMode::HomePanel;
        return Result<void>::Success();
    }

    const ErrorCode error = exists.Error();
    if (error == ErrorCode::OutOfMemory) {
        state_ = State::MemoryOnly;
        return Result<void>::Failure(error);
    }

    if (error == ErrorCode::CorruptData || error == ErrorCode::CapacityExceeded) {
        mode_ = StartupProjectMode::MostRecentProject;
        Log::Warning(LogEditorFramework,
                     "The auto-load file '{File}' is not a project path ({Error}); the next "
                     "opened project replaces it",
                     file, ErrorCodeName(error));
        return Result<void>::Success();
    }

    state_ = State::Unavailable;
    mode_ = StartupProjectMode::HomePanel;
    Log::Warning(LogEditorFramework,
                 "The auto-load file '{File}' could not be read ({Error}); Load on Startup cannot "
                 "be changed in this run",
                 file, ErrorCodeName(error));
    return Result<void>::Success();
}

void StartupProject::OpenUserFile() noexcept {
    String file(file_.GetAllocator());
    Result<void> opened = MakeUserDataPath(ShellAutoLoadProjectFile, file);
    if (opened) {
        opened = Open(file.View());
    }

    if (!opened) {
        state_ = State::Unavailable;
        Log::Warning(LogEditorFramework,
                     "The auto-load file could not be opened ({Error}); Load on Startup cannot be "
                     "changed in this run",
                     ErrorCodeName(opened.Error()));
    }
}

Result<void> StartupProject::SetMode(StartupProjectMode mode) noexcept {
    if (state_ == State::Unavailable) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (mode == mode_) {
        return Result<void>::Success();
    }

    if (state_ == State::File) {
        const Result<void> stored = mode == StartupProjectMode::MostRecentProject
                                        ? WriteAutoLoadProject(file_.View(), current_.View())
                                        : RemoveAutoLoadProject(file_.View());
        if (!stored) {
            Log::Warning(LogEditorFramework,
                         "The auto-load file '{File}' could not be changed ({Error})", file_.View(),
                         ErrorCodeName(stored.Error()));
            return stored;
        }
    }

    mode_ = mode;
    return Result<void>::Success();
}

void StartupProject::SetCurrentProject(StringView descriptorPath) noexcept {
    if (auto stored = current_.TryAssign(descriptorPath); !stored) {
        current_.Clear();
        Log::Warning(LogEditorFramework,
                     "The project '{Project}' could not be kept for the next start ({Error})",
                     descriptorPath, ErrorCodeName(stored.Error()));
    }
}

void StartupProject::StoreCurrentProject() noexcept {
    if (state_ != State::File || mode_ != StartupProjectMode::MostRecentProject ||
        current_.IsEmpty()) {
        return;
    }

    if (auto stored = WriteAutoLoadProject(file_.View(), current_.View()); !stored) {
        Log::Warning(LogEditorFramework,
                     "The project '{Project}' could not be kept for the next start ({Error})",
                     current_.View(), ErrorCodeName(stored.Error()));
    }
}

void StartupProject::FinishStartup() noexcept {
    // 파일을 읽지 못한 실행(Unavailable)도 첫 화면까지 왔으면 표지를 지운다.
    if (file_.IsEmpty()) {
        return;
    }

    if (auto removed = RemoveAutoLoadInProgress(file_.View()); !removed) {
        Log::Warning(LogEditorFramework,
                     "The auto-load marker of '{File}' could not be removed ({Error}); the next "
                     "start skips auto-load",
                     file_.View(), ErrorCodeName(removed.Error()));
    }
}

} // namespace rocks::editor
