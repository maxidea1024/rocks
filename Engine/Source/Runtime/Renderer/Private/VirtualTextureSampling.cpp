#include <Renderer/VirtualTextureCells.h>
#include <Renderer/VirtualTextureSampling.h>

#include "PowerOfTwo.h"

namespace rocks::render {

VirtualTextureLookupConstants
MakeVirtualTextureLookupConstants(const VirtualTextureDesc& desc,
                                  const VirtualTexturePoolLayout& layout, IntVec2 poolTiles,
                                  uint32 space, float mipBias, uint32 maxAnisotropy) noexcept {
    const float padded = static_cast<float>(layout.PaddedTileSize());
    const bool usesCells = desc.isAdaptive && UsesVirtualTextureCells(desc.columns, desc.rows);
    const uint32 cellLevels =
        usesCells ? MakeVirtualTextureTableLayout(desc.columns, desc.rows).cellLevels : 0;
    VirtualTextureLookupConstants constants{};
    constants.pages =
        shader::ShaderFloat4{static_cast<float>(desc.columns), static_cast<float>(desc.rows),
                             static_cast<float>(desc.maxLevel), mipBias};
    constants.tile = shader::ShaderFloat4{static_cast<float>(layout.tileSize), padded,
                                          static_cast<float>(space), 1.0f};
    constants.pool =
        shader::ShaderFloat4{1.0f / (static_cast<float>(poolTiles.x) * padded),
                             1.0f / (static_cast<float>(poolTiles.y) * padded),
                             static_cast<float>(maxAnisotropy), static_cast<float>(cellLevels)};
    return constants;
}

IntVec2 VirtualTextureFeedbackOffset(uint64 frame, uint32 tileSize) noexcept {
    const uint32 axisBits = FloorLog2(tileSize);
    const uint32 index = static_cast<uint32>(frame % (uint64{tileSize} * tileSize));
    // 프레임의 낮은 bit가 자리의 높은 bit를 정하므로 이어지는 프레임이 멀리 떨어진다. bit를 뒤집은
    // Morton 번호에서 짝수 bit가 x, 홀수 bit가 y다.
    uint32 x = 0;
    uint32 y = 0;
    for (uint32 bit = 0; bit < axisBits; ++bit) {
        const uint32 target = axisBits - 1 - bit;
        y |= (index >> (bit * 2) & 1u) << target;
        x |= (index >> (bit * 2 + 1) & 1u) << target;
    }

    return IntVec2(static_cast<int32>(x), static_cast<int32>(y));
}

IntVec2 VirtualTextureFeedbackTiles(IntVec2 renderSize, uint32 tileSize) noexcept {
    const int32 size = static_cast<int32>(tileSize);
    return IntVec2((renderSize.x + size - 1) / size, (renderSize.y + size - 1) / size);
}

VirtualTextureFeedbackConstants MakeVirtualTextureFeedbackConstants(uint64 frame, uint32 tileSize,
                                                                    uint32 firstRow) noexcept {
    const IntVec2 offset = VirtualTextureFeedbackOffset(frame, tileSize);
    VirtualTextureFeedbackConstants constants{};
    constants.virtualTextureFeedbackSelection =
        shader::ShaderUint4{tileSize, static_cast<uint32>(offset.x), static_cast<uint32>(offset.y),
                            static_cast<uint32>(frame / (uint64{tileSize} * tileSize))};
    constants.virtualTextureFeedbackPlace =
        shader::ShaderUint4{firstRow, static_cast<uint32>(frame), 0u, 0u};
    return constants;
}

} // namespace rocks::render
