// weightmap 텍스처 조립(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 5 — UE ChannelOffsets,
// LandscapeEditInterface.cpp:31, mip은 GenerateMipsPS — LandscapeEditLayersWeightmaps.usf:426–488).
#include <Platform/Memory.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>

namespace rocks {

namespace {

// channel 주인이 입력 안을 가리키고 평면 길이가 정점 수이면 plane에 그 평면을 넣고 true다.
bool WeightmapResolveOwner(const TerrainWeightmapChannelOwner& owner,
                           Span<const TerrainWeightmapComponentLayers> components,
                           usize vertexCount, Span<const uint8>& plane) noexcept {
    if (owner.componentIndex < 0 || static_cast<usize>(owner.componentIndex) >= components.Size()) {
        return false;
    }

    const Span<const Span<const uint8>> layers =
        components[static_cast<usize>(owner.componentIndex)].layers;
    if (owner.layerIndex < 0 || static_cast<usize>(owner.layerIndex) >= layers.Size()) {
        return false;
    }

    plane = layers[static_cast<usize>(owner.layerIndex)];
    return plane.Size() == vertexCount;
}

bool WeightmapIsEmptyOwner(const TerrainWeightmapChannelOwner& owner) noexcept {
    return owner.componentIndex == TerrainWeightmapChannelOwner::NoOwner &&
           owner.layerIndex == TerrainWeightmapChannelOwner::NoOwner;
}

// 평면을 규칙 1 배치로 mip 0의 channel에 쓴다.
void WeightmapWritePlane(const TerrainComponentTexels& texels, int32 channel,
                         Span<const uint8> weights, uint8* texel) noexcept {
    const int32 side = texels.ComponentTexels();
    const usize verticesPerSide = static_cast<usize>(texels.VerticesPerSide());
    const usize channelByte = TerrainRenderData::WeightChannelByte(channel);
    for (int32 y = 0; y < side; ++y) {
        const usize vertexY = static_cast<usize>(texels.TexelVertex(y));
        for (int32 x = 0; x < side; ++x) {
            texel[channelByte] =
                weights[vertexY * verticesPerSide + static_cast<usize>(texels.TexelVertex(x))];
            texel += TerrainComponentTexels::BytesPerTexel;
        }
    }
}

} // namespace

Result<void> TerrainRenderData::WriteWeightmapChannel(const TerrainComponentTexels& texels,
                                                      int32 channel, Span<const uint8> weights,
                                                      Span<uint8> mipChain) noexcept {
    if (texels.MipCount() < 1 || channel < 0 || channel >= WeightChannelCount ||
        weights.Size() != texels.VertexCount() || mipChain.Size() != texels.MipChainByteSize()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    WeightmapWritePlane(texels, channel, weights, mipChain.Data());
    return Result<void>::Success();
}

Result<void> TerrainRenderData::BuildWeightmapMips(
    const TerrainComponentTexels& texels, const TerrainWeightmapTexture& texture,
    Span<const TerrainWeightmapComponentLayers> components, Span<uint8> mipChain) noexcept {
    if (texels.MipCount() < 1 || mipChain.Size() != texels.MipChainByteSize() ||
        texture.channelsInUse < 0 || texture.channelsInUse > WeightChannelCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize vertexCount = texels.VertexCount();
    Span<const uint8> planes[WeightChannelCount] = {};
    for (int32 channel = 0; channel < WeightChannelCount; ++channel) {
        const TerrainWeightmapChannelOwner& owner = texture.channels[channel];
        if (channel >= texture.channelsInUse) {
            if (!WeightmapIsEmptyOwner(owner)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        if (!WeightmapResolveOwner(owner, components, vertexCount, planes[channel])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 쓰지 않는 channel은 0이다.
    const usize side = static_cast<usize>(texels.ComponentTexels());
    platform::MemoryZero(mipChain.Data(), side * side * TerrainComponentTexels::BytesPerTexel);
    for (int32 channel = 0; channel < texture.channelsInUse; ++channel) {
        WeightmapWritePlane(texels, channel, planes[channel], mipChain.Data());
    }

    return GenerateMips(texels, TerrainMipKind::Weightmap, mipChain);
}

} // namespace rocks
