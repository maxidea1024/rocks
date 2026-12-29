#include "PolyteInfluenceCode.h"

namespace rocks::polyte_build {

VertexInfluences QuantizeInfluences(const float* values, const PolyteVertexFormat& format,
                                    uint32 weightBits) noexcept {
    uint64 total = 0;
    for (uint32 index = 0; index < format.influences; ++index) {
        total += static_cast<uint32>(values[format.InfluenceAt(index) + 1]);
    }

    // 내림한 뒤 남은 몫을 버린 것이 많은 영향부터 1씩 준다.
    const uint32 target = (1u << weightBits) - 1u;
    uint32 weights[PolyteMaxInfluences] = {};
    uint64 dropped[PolyteMaxInfluences] = {};
    uint32 left = target;
    for (uint32 index = 0; index < format.influences; ++index) {
        const uint64 scaled =
            static_cast<uint64>(values[format.InfluenceAt(index) + 1]) * uint64{target};
        weights[index] = static_cast<uint32>(scaled / total);
        dropped[index] = scaled % total;
        left -= weights[index];
    }

    for (; left != 0; --left) {
        uint32 most = 0;
        for (uint32 index = 1; index < format.influences; ++index) {
            most = dropped[index] > dropped[most] ? index : most;
        }

        ++weights[most];
        dropped[most] = 0;
    }

    VertexInfluences result;
    for (uint32 index = 0; index < format.influences; ++index) {
        if (weights[index] == 0) {
            continue;
        }

        const InfluenceCode item{static_cast<uint16>(values[format.InfluenceAt(index)]),
                                 static_cast<uint16>(weights[index])};
        uint32 at = result.count;
        while (at != 0 && (result.items[at - 1].weight < item.weight ||
                           (result.items[at - 1].weight == item.weight &&
                            result.items[at - 1].bone > item.bone))) {
            result.items[at] = result.items[at - 1];
            --at;
        }

        result.items[at] = item;
        ++result.count;
    }

    return result;
}

} // namespace rocks::polyte_build
