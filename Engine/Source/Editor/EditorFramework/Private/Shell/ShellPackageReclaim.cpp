#include "ShellPackageReclaim.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

void ShellPackageReclaim::Tick(double seconds) noexcept {
    if (!assets_.IsOpen() || !assets_.Packages().NeedsReclaim()) {
        waiting_ = false;
        active_ = false;
        return;
    }

    if (!active_) {
        if (!waiting_) {
            waiting_ = true;
            startSeconds_ = seconds + DelaySeconds;
        }

        if (seconds < startSeconds_) {
            return;
        }

        waiting_ = false;
        active_ = true;
    }

    EditorPackageSet& packages = assets_.Packages();
    const auto stepped = packages.Reclaim(budget_);
    const ErrorCode error = stepped ? ErrorCode::None : stepped.Error();
    if (error == ErrorCode::Busy) {
        return;
    }

    if (error != reported_) {
        reported_ = error;
        if (error != ErrorCode::None) {
            Log::Warning(LogEditorFramework,
                         "The memory of closed assets could not be reclaimed ({Error}); the editor "
                         "tries again",
                         ErrorCodeName(error));
        }
    }

    // 도중에 닫은 패키지와 실패한 회수는 다시 기다렸다가 거둔다.
    active_ = error == ErrorCode::None && packages.IsReclaiming();
}

} // namespace rocks::editor
