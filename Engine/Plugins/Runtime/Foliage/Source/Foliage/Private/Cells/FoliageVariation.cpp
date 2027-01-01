// 식생마다 정해진 수(Docs/Design/Foliage 8.5절).
#include <Foliage/Cells/FoliageVariation.h>

namespace rocks {

namespace {

// splitmix64의 마무리다. MixHash(Core/Hash/TypeHash.h)는 실행 중의 분포용이라 바뀔 수 있다. 이
// 값은 저장하므로 따로 둔다.
constexpr uint64 MixFoliage(uint64 value) noexcept {
    value ^= value >> 30;
    value *= 0xbf58476d1ce4e5b9ull;
    value ^= value >> 27;
    value *= 0x94d049bb133111ebull;
    return value ^ (value >> 31);
}

constexpr uint64 AddToFoliage(uint64 hash, uint64 value) noexcept {
    return MixFoliage(hash + 0x9e3779b97f4a7c15ull + value);
}

} // namespace

uint16 FoliageVariation::Of(IntVec2 cell, const AssetId& type, uint32 id) noexcept {
    const uint64 place = uint64{static_cast<uint32>(cell.x)} << 32 | static_cast<uint32>(cell.y);
    uint64 hash = AddToFoliage(0, place);
    hash = AddToFoliage(hash, type.value.high);
    hash = AddToFoliage(hash, type.value.low);
    hash = AddToFoliage(hash, id);
    return static_cast<uint16>(hash >> 48);
}

float FoliageVariation::Random(uint16 variation) noexcept {
    // float의 가수에 다 들어가는 24 bit만 쓴다. 그래서 1이 되지 않는다.
    return static_cast<float>(AddToFoliage(1, variation) >> 40) / 16777216.0f;
}

} // namespace rocks
