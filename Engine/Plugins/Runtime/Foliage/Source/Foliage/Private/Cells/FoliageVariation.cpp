// 식생마다 정해진 수(Docs/Design/Foliage 8.5절).
#include <Foliage/Cells/FoliageVariation.h>
#include <Foliage/FoliageHash.h>

namespace rocks {

uint16 FoliageVariation::Of(IntVec2 cell, const AssetId& type, uint32 id) noexcept {
    const uint64 place = uint64{static_cast<uint32>(cell.x)} << 32 | static_cast<uint32>(cell.y);
    const uint64 hash = AddFoliageHash(AddFoliageHash(AddFoliageHash(0, place), type), id);
    return static_cast<uint16>(hash >> 48);
}

float FoliageVariation::Random(uint16 variation) noexcept {
    // float의 가수에 다 들어가는 24 bit만 쓴다. 그래서 1이 되지 않는다.
    return static_cast<float>(AddFoliageHash(1, variation) >> 40) / 16777216.0f;
}

} // namespace rocks
