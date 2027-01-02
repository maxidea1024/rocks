// 숲 하나를 정하는 에셋(Docs/Design/Foliage 13.2절).
#include <Core/Error.h>
#include <Foliage/FoliageSpawner.h>

namespace rocks {

FoliageSpawner::FoliageSpawner(Allocator& allocator) noexcept : foliageTypes(allocator) {
}

Result<void> FoliageSpawner::ValidateValues() const noexcept {
    // NaN은 거짓이다.
    const bool valid = tileSize >= MinTileSize && tileSize <= MaxTileSize && numUniqueTiles >= 1 &&
                       numUniqueTiles <= MaxUniqueTiles;
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
