#include <AssetDatabase/OpenedPackages.h>

#include "AssetDatabaseLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

OpenedPackages::OpenedPackages(Allocator& allocator, EditorPackageSet& packages) noexcept
    : packages_(packages), before_(allocator) {
}

OpenedPackages::~OpenedPackages() noexcept {
    Close("an unfinished operation");
}

Result<void> OpenedPackages::Begin() noexcept {
    Result<void> collected = packages_.CollectOpen(before_);
    active_ = collected.IsOk();
    return collected;
}

void OpenedPackages::Close(StringView subject) noexcept {
    if (!active_) {
        return;
    }

    active_ = false;
    if (auto closed = packages_.DiscardOpened(before_.View()); !closed) {
        Log::Warning(LogAssetDatabase,
                     "The packages opened for {Subject} could not be closed ({Error}); they stay "
                     "open",
                     subject, ErrorCodeName(closed.Error()));
    }
}

} // namespace rocks
