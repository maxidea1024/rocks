#include "OpenedPackages.h"

#include "ClipRetargetLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::clip_retarget {

OpenedPackages::OpenedPackages(EditorPackageSet& set, Allocator& allocator) noexcept
    : set_(&set), before_(allocator) {
}

OpenedPackages::~OpenedPackages() {
    if (!begun_) {
        return;
    }

    if (auto closed = set_->CloseTemporary(before_.View()); !closed) {
        Log::Error(LogClipRetarget, "Cannot close the packages opened for retargeting: {}",
                   ErrorCodeName(closed.Error()));
    }
}

Result<void> OpenedPackages::Begin() noexcept {
    auto collected = set_->CollectOpen(before_);
    begun_ = collected.IsOk();
    return collected;
}

} // namespace rocks::clip_retarget
