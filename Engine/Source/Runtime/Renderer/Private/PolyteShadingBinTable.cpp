#include <Core/Math/MathUtility.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Shared/PolyteShadingLayout.h>

namespace rocks::render {

static_assert(PolyteShadingBinCapacity == polyte_layout::PolyteShadingBinLimit - 1u);

namespace polyte_shading_bin_table_file {

uint64 WordOf(SlotHandle slot) noexcept {
    return static_cast<uint64>(slot.generation) << 32 | static_cast<uint64>(slot.index);
}

} // namespace polyte_shading_bin_table_file

using namespace polyte_shading_bin_table_file;

uint64 PolyteShadingKeyHash::operator()(const PolyteShadingKey& key) const noexcept {
    const uint64 state = (key.state.receivesDecals ? 1u : 0u) |
                         (key.state.castContactShadow ? 2u : 0u) |
                         (key.state.alphaHoldout ? 4u : 0u) | (key.state.selfShadowOnly ? 8u : 0u);
    return HashCombine(HashCombine(MixHash(WordOf(key.material.slot)), state),
                       MixHash(WordOf(key.lightmapAtlas.slot)));
}

PolyteShadingBinTable::PolyteShadingBinTable(Allocator& allocator, uint32 capacity) noexcept
    : entries_(allocator), numberOf_(allocator),
      numbers_(allocator, math::Min(capacity, PolyteShadingBinCapacity)) {
}

Result<uint32> PolyteShadingBinTable::Acquire(const PolyteShadingKey& key) noexcept {
    using Out = Result<uint32>;
    if (const uint32* number = numberOf_.Find(key); number != nullptr) {
        ++entries_[*number - 1].users;
        return Out::Success(*number);
    }

    auto place = numbers_.Allocate(1);
    if (!place) {
        return place.Error() == ErrorCode::CapacityExceeded ? Out::Success(0u)
                                                            : Out::Failure(place.Error());
    }

    if (entries_.Size() < numbers_.Size()) {
        if (auto resized = entries_.TryResize(numbers_.Size()); !resized) {
            numbers_.Free(place.Value(), 1);
            return Out::Failure(resized.Error());
        }
    }

    const uint32 number = place.Value() + 1;
    if (auto inserted = numberOf_.Insert(key, number); !inserted) {
        numbers_.Free(place.Value(), 1);
        return Out::Failure(inserted.Error());
    }

    entries_[place.Value()] = Entry{key, 1};
    return Out::Success(number);
}

void PolyteShadingBinTable::Release(uint32 bin) noexcept {
    if (bin == 0) {
        return;
    }

    Entry& entry = entries_[bin - 1];
    if (--entry.users == 0) {
        (void)numberOf_.Erase(entry.key);
        numbers_.Free(bin - 1, 1);
    }
}

} // namespace rocks::render
