#include "HlodTemporaryPackages.h"

#include "HlodBuildLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

HlodTemporaryPackages::HlodTemporaryPackages(Allocator& allocator,
                                             EditorPackageSet& packages) noexcept
    : packages_(packages), before_(allocator) {
}

HlodTemporaryPackages::~HlodTemporaryPackages() {
    if (!isBegun_) {
        return;
    }

    if (auto closed = packages_.DiscardOpened(before_.View()); !closed) {
        Log::Warning(LogHlodBuild,
                     "A package opened to publish baked HLOD could not be closed: {Error}; it "
                     "stays open",
                     ErrorCodeName(closed.Error()));
    }
}

Result<void> HlodTemporaryPackages::Begin() noexcept {
    auto listed = packages_.CollectOpen(before_);
    isBegun_ = listed.IsOk();
    return listed;
}

} // namespace rocks
