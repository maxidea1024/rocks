#include "ShellLayout.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <HostConfig/HostSettings.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace {

// 사용자 폴더 아래 배치 폴더다(Docs/Design/RocksStrata 20.2절 STD33).
constexpr StringView UserLayoutsSubdirectory = "/RocksStrata/Config/Layouts";

} // namespace

Result<void> UserLayoutsDirectory(String& out) noexcept {
    if (auto found = UserDataDirectory(out); !found) {
        return found;
    }

    return out.TryAppend(UserLayoutsSubdirectory);
}

ShellLayout::ShellLayout(Allocator& allocator, ui::DockManager& area) noexcept
    : allocator_(allocator), area_(area), directory_(allocator), defaultLayout_(allocator) {
}

Result<void> ShellLayout::EnableUserFile() noexcept {
    String root(allocator_);
    if (auto found = UserLayoutsDirectory(root); !found) {
        if (found.Error() == ErrorCode::OutOfMemory) {
            return found;
        }

        Log::Error(LogEditorFramework,
                   "The user data folder could not be found ({Error}); the panel layout is not "
                   "saved or restored this run",
                   ErrorCodeName(found.Error()));
        return Result<void>::Success();
    }

    return EnableFile(root.View());
}

Result<void> ShellLayout::EnableFile(StringView directory) noexcept {
    if (file_) {
        Log::Error(LogEditorFramework, "The shell layout file was enabled twice");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = directory_.TryAssign(directory); !assigned) {
        return assigned;
    }

    auto made = UniquePtr<LayoutFile>::TryMake(allocator_, allocator_, directory_.View(),
                                               ShellLayoutName, ShellLayoutVersion);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    file_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> ShellLayout::CaptureDefault() noexcept {
    return area_.SaveLayout(ShellLayoutVersion, defaultLayout_);
}

Result<LayoutRestoreState> ShellLayout::RestoreSaved() noexcept {
    if (!file_) {
        return Result<LayoutRestoreState>::Success(LayoutRestoreState::Missing);
    }

    return file_->Restore(area_);
}

Result<void> ShellLayout::Save() noexcept {
    if (!file_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return file_->Save(area_);
}

Result<void> ShellLayout::Reset() noexcept {
    if (defaultLayout_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    areaRevealer_.ExecuteIfBound();
    return area_.RestoreLayout(ShellLayoutVersion, defaultLayout_.View());
}

} // namespace rocks::editor
