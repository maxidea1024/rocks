#include "ExtractGame.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Platform/Clock.h>

namespace rocks::bake_extract {

Result<ObjectHandle> ExtractGame::Open(AssetId asset) noexcept {
    const uint64 start = platform::MonotonicNanoseconds();
    auto opened = packages.Open(asset);
    openNanoseconds += platform::MonotonicNanoseconds() - start;
    return opened;
}

} // namespace rocks::bake_extract
