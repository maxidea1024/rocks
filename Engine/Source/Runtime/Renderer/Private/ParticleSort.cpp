#include <Renderer/ParticleSort.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

constexpr uint32 ParticleSortSignBit = 0x8000'0000u;
constexpr uint32 ParticleSortDigitBits = 8;
constexpr uint32 ParticleSortDigits = 4;
constexpr uint32 ParticleSortBuckets = 1u << ParticleSortDigitBits;

} // namespace

uint32 MakeParticleSortKey(float value, bool ascending) noexcept {
    if (!math::IsFinite(value)) {
        return ParticleSortLastKey;
    }

    const uint32 bits = platform::BitCast<uint32>(value);
    const uint32 ordered = value >= 0.0f ? (bits | ParticleSortSignBit) : ~bits;
    return ascending ? ordered : ~ordered;
}

void SortParticles(Span<ParticleSortEntry> entries, Span<ParticleSortEntry> scratch,
                   bool radix) noexcept {
    if (!radix) {
        algo::Sort(
            entries, [](const ParticleSortEntry& left, const ParticleSortEntry& right) noexcept {
                return left.key != right.key ? left.key < right.key : left.index < right.index;
            });
        return;
    }

    // 8 bit씩 넷인 안정 기수 정렬이다. 짝수 번이라 결과가 entries에 남는다.
    ParticleSortEntry* source = entries.Data();
    ParticleSortEntry* target = scratch.Data();
    const usize count = entries.Size();
    for (uint32 digit = 0; digit < ParticleSortDigits; ++digit) {
        const uint32 shift = digit * ParticleSortDigitBits;
        uint32 offsets[ParticleSortBuckets] = {};
        for (usize index = 0; index < count; ++index) {
            ++offsets[(source[index].key >> shift) & (ParticleSortBuckets - 1u)];
        }

        uint32 total = 0;
        for (uint32& offset : offsets) {
            const uint32 size = offset;
            offset = total;
            total += size;
        }

        for (usize index = 0; index < count; ++index) {
            const uint32 bucket = (source[index].key >> shift) & (ParticleSortBuckets - 1u);
            target[offsets[bucket]++] = source[index];
        }

        ParticleSortEntry* const swapped = source;
        source = target;
        target = swapped;
    }
}

} // namespace rocks::render
