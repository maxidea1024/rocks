#include "StagedBulk.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>

namespace rocks {

Result<void> StageBulkRef(EditorPackageSet& packages, AssetId id, MemoryBulkSource& bulk,
                          BulkDataRef& ref, Allocator& allocator) noexcept {
    auto bytes = bulk.ReadBulk(ref);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<uint8> copy(allocator);
    if (auto copied = copy.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    auto staged = packages.StageBulk(id, Move(copy));
    if (!staged) {
        return Result<void>::Failure(staged.Error());
    }

    ref = staged.Value();
    return Result<void>::Success();
}

} // namespace rocks
