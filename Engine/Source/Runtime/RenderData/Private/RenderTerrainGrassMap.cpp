#include <RenderData/RenderTerrainGrassMap.h>

namespace rocks::render {

namespace {

// 다른 readback tag(편집 picking 등)와 가르는 위 16 bit("GR")다.
constexpr uint64 TerrainGrassMapTagMagic = 0x4752;
constexpr uint32 TerrainGrassMapTexelBytes = 4;

// weight 하나가 놓인 장과 채널이다.
struct WeightPlace {
    uint32 layer = 0;
    uint32 channel = 0;
};

WeightPlace WeightPlaceOf(uint32 weight) noexcept {
    // 장 0은 (높이 위, 높이 아래, weight 1, weight 0)이다.
    if (weight < 2) {
        return WeightPlace{0, 3 - weight};
    }

    return WeightPlace{1 + (weight - 2) / 4, (weight - 2) % 4};
}

Result<void> DecodeInto(Span<const uint8> pixels, const TerrainGrassMapLayout& layout,
                        Array<uint16>& heights, Array<uint8>& weights,
                        Array<uint8>& physicalMaterials) noexcept {
    const uint32 verts = layout.verts;
    const uint32 weightCount = layout.weightCount;
    const uint32 layers = TerrainGrassMapLayerCount(weightCount, layout.readsPhysicalMaterial);
    const usize count = static_cast<usize>(verts) * verts;
    if (count == 0 || pixels.Size() != count * layers * TerrainGrassMapTexelBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto sized = heights.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = weights.TryResize(count * weightCount); !sized) {
        return sized;
    }

    if (auto sized = physicalMaterials.TryResize(layout.readsPhysicalMaterial ? count : 0);
        !sized) {
        return sized;
    }

    const usize rowBytes = static_cast<usize>(verts) * layers * TerrainGrassMapTexelBytes;
    for (uint32 y = 0; y < verts; ++y) {
        const uint8* row = pixels.Data() + y * rowBytes;
        const usize first = static_cast<usize>(y) * verts;
        for (uint32 x = 0; x < verts; ++x) {
            const uint8* texel = row + static_cast<usize>(x) * TerrainGrassMapTexelBytes;
            heights[first + x] = static_cast<uint16>((texel[0] << 8) | texel[1]);
        }

        for (uint32 weight = 0; weight < weightCount; ++weight) {
            const WeightPlace place = WeightPlaceOf(weight);
            const uint8* source =
                row + (static_cast<usize>(place.layer) * verts) * TerrainGrassMapTexelBytes +
                place.channel;
            uint8* plane = weights.Data() + weight * count + first;
            for (uint32 x = 0; x < verts; ++x) {
                plane[x] = source[static_cast<usize>(x) * TerrainGrassMapTexelBytes];
            }
        }

        if (layout.readsPhysicalMaterial) {
            const uint8* source =
                row + (static_cast<usize>(layers - 1) * verts) * TerrainGrassMapTexelBytes;
            for (uint32 x = 0; x < verts; ++x) {
                physicalMaterials[first + x] =
                    source[static_cast<usize>(x) * TerrainGrassMapTexelBytes];
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

uint64 EncodeTerrainGrassMapTag(const TerrainGrassMapTag& tag) noexcept {
    return (TerrainGrassMapTagMagic << 48) | ((static_cast<uint64>(tag.error) & 0xFFFFu) << 32) |
           tag.request;
}

bool DecodeTerrainGrassMapTag(uint64 value, TerrainGrassMapTag& out) noexcept {
    if (value >> 48 != TerrainGrassMapTagMagic) {
        return false;
    }

    out.request = static_cast<uint32>(value & 0xFFFF'FFFFu);
    out.error = static_cast<ErrorCode>((value >> 32) & 0xFFFFu);
    return true;
}

Result<void> DecodeTerrainGrassMap(Span<const uint8> pixels, const TerrainGrassMapLayout& layout,
                                   Array<uint16>& heights, Array<uint8>& weights,
                                   Array<uint8>& physicalMaterials) noexcept {
    heights.Clear();
    weights.Clear();
    physicalMaterials.Clear();
    if (layout.weightCount > TerrainGrassMapMaxWeights) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto decoded = DecodeInto(pixels, layout, heights, weights, physicalMaterials);
    if (!decoded) {
        heights.Clear();
        weights.Clear();
        physicalMaterials.Clear();
    }

    return decoded;
}

} // namespace rocks::render
