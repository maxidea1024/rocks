#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "OpenedPackages.h"

#include "LevelMeshBatchingEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

OpenedPackages::OpenedPackages(Allocator& allocator, EditorPackageSet& packages) noexcept
    : packages_(packages), before_(allocator) {
}

OpenedPackages::~OpenedPackages() noexcept {
    Close("a level");
}

Result<void> OpenedPackages::Begin() noexcept {
    before_.Clear();
    Result<void> collected = packages_.CollectOpen(before_);
    active_ = collected.IsOk();
    return collected;
}

void OpenedPackages::Close(StringView subject) noexcept {
    if (!active_) {
        return;
    }

    active_ = false;
    Result<void> closed = packages_.CloseTemporary(before_.View());
    if (!closed && closed.Error() == ErrorCode::Busy) {
        Log::Warning(LogLevelMeshBatchingEditor,
                     "The unsaved result of batching {Subject} is discarded", subject);
        closed = packages_.CloseOpened(before_.View());
    }

    if (!closed) {
        Log::Warning(LogLevelMeshBatchingEditor,
                     "The packages opened to batch {Subject} could not be closed ({Error})",
                     subject, ErrorCodeName(closed.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
