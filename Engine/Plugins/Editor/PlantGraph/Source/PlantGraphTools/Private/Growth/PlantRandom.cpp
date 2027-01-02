// 성장의 난수(Docs/Design/Foliage 16.3절).
#include "PlantRandom.h"

#include <Core/Hash/Fnv1a.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>

namespace rocks::plant {

namespace {

// 수들을 작은 쪽 byte부터 늘어놓아 섞는다. 나온 값은 RandomStream이 한 번 더 흩는다.
RandomStream PlantStream(uint64 key, PlantRandomUse use, uint32 first, uint32 second,
                         uint32 third) noexcept {
    const uint64 words[] = {key, static_cast<uint64>(use) << 32 | first,
                            static_cast<uint64>(second) << 32 | third};
    char bytes[sizeof(words)] = {};
    for (usize at = 0; at < sizeof(words); ++at) {
        bytes[at] = static_cast<char>(words[at / 8] >> (at % 8 * 8) & 0xff);
    }

    return RandomStream(Fnv1a64(StringView(bytes, sizeof(bytes))));
}

} // namespace

uint64 PlantLineageKey(uint64 parent, PlantRandomUse use, uint32 index) noexcept {
    RandomStream stream = PlantStream(parent, use, index, 0, 0);
    const uint64 high = stream.NextUInt32();
    const uint64 key = high << 32 | stream.NextUInt32();
    return key != 0 ? key : 1;
}

float PlantRandom::Value(uint64 key, PlantRandomUse use, uint32 year, uint32 index) const noexcept {
    return PlantStream(key, use, index, seed_, year).NextFloat01();
}

int32 PlantRandom::Count(uint64 key, PlantRandomUse use, int32 minimum, int32 maximum,
                         uint32 index) const noexcept {
    const float span = static_cast<float>(maximum - minimum);
    const float picked = Value(key, use, 0, index) * span;
    return minimum + static_cast<int32>(math::Floor(picked + 0.5f));
}

} // namespace rocks::plant
