#include "ShellSettingsSync.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

bool ShellSettingsSync::Tick() noexcept {
    if (settings_ == nullptr) {
        return true;
    }

    auto synced = settings_->Sync();
    if (synced) {
        if (reported_ != ErrorCode::None) {
            Log::Info(LogEditorFramework, "The settings sync recovered");
            reported_ = ErrorCode::None;
        }

        return true;
    }

    if (synced.Error() != reported_) {
        Log::Error(LogEditorFramework,
                   "The settings could not be synced ({Error}); changed settings files and edits "
                   "wait for the next successful sync",
                   ErrorCodeName(synced.Error()));
        reported_ = synced.Error();
    }

    return false;
}

} // namespace rocks::editor
